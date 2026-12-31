# 2027-01-01 Sol-Attn2 (arXiv:2612.45446v1) Blackwell SM120 実装・最適化ログ

## 概要
論文 **Sol-Attn2: Unifying Attention Sparsification and Quantization for Efficient Video Generation** (arXiv:2612.45446v1, Li et al., NVIDIA, 2026-12-28) の 2 大コア技術である **Approximation as Smoothing**（量子化済みキー重心による残差 4-bit 量子化＋オンチップ coarse score の 3 用途再利用）および **Sol-Exp**（SFU `exp2f` を使わない FP8 E4M3 subnormal 直接ビットパック NVFP4 Softmax と smoothing offset 折りたたみ）を、Strata の Blackwell SM120/SM121 (`sm_120a`) 向けクリーンルーム MIT CUDA カーネルとして実装・実機検証した。

## 背景・要求
- ユーザー要求: `https://arxiv.org/html/2612.45446v1` を取り入れて `zapabob/Strata` を高速化最適化したい。
- 適用基準:
  - PC 全体ベースライン: `deepresearch-defense-standard` -> `milspec-codex-standard`（`C:\Users\downl\_docs\prompts\CLAUDE-FABLE-5.md` は未配置のためブロッカーとして記録し、より厳格な MILSPEC/SOP およびプロジェクト `AGENTS.md` を適用）。
  - プロジェクト基準 (`C:\Dev\Strata\AGENTS.md`):
    - 100% クリーンルーム MIT（`check_no_ggml.py --sources` ゼロ違反）。
    - 新機能は opt-in（`STRATA_SOL_ATTN2=1`、デフォルト OFF で既存経路無変更）。
    - `cuda_spill_guard` 要件（全カーネル 0 bytes local-memory spill）。
    - 精度検証（FP32 exact reference 対比 rel-L2 / cosine / max error + アブレーション）および同一実機での ABBA レイテンシ実測。

## 前提・判断
- 実機環境: Windows 11, Visual Studio 2022 BuildTools, CUDA Toolkit 13.5 (`V13.5.79`), NVIDIA GeForce RTX 5060 Ti (`sm_120`, 16 GB VRAM) + RTX 3080 (`sm_86`, 10 GB VRAM)。
- `engine/cmake/backends/cuda.cmake` の既存 Blackwell 専用ライブラリ `strata_pf_fp4`（`120a-real` / `121a-real`、非 SM120 環境では `*_absent.cpp` スタブへ自動フォールバック）に統合することで、他アーキテクチャ・他バックエンド（HIP/SYCL/Metal/CPU）のビルドを一切壊さない最小安全構成とした。
- `HD = 128` および Strata 主力ジオメトリ（Qwen4 / Flash-Next）の `HD = 256` の両方に対応し、Causal（LLM Prefill 用、対角ブロック＋先頭シンクブロック強制選択）および Bidirectional（動画/画像 DiT 用）の両方をサポートした。
- `HD = 256` で初期実装時に発生した 64 B レジスタスピルに対し、後半 128 次元の出力アキュムレータを FP16 共有メモリ (`s_o_hi[64][128]`, 16 KB、合計 smem 42,048 B < 48 KB) に退避することで **0 bytes stack frame, 0 bytes spill** を達成した。

## 変更対象ファイル
- [新規] `engine/include/strata/kernels/sol_attn2_sm120.hpp` — Sol-Attn2 公開 API (`SolAttn2Config`, `prepare_kv_f16`, `quantize_q_f16`, `forward`, `dense_fp16_tc_baseline`, `available`, `enabled`)
- [新規] `engine/src/kernels/cuda/sol_attn2_sm120.cu` — Blackwell SM120a NVFP4 Tensor Core (`mma.sync.aligned.kind::mxf4nvf4.block_scale.scale_vec::4X.m16n8k64.row.col.f32.e2m1.e2m1.f32.ue4m3`) + Sol-Exp (`cvt.rn.satfinite.e4m3x2.f32`) 実装
- [新規] `engine/src/kernels/cuda/sol_attn2_sm120_absent.cpp` — 非 SM120 / 非 CUDA13 ビルド用スタブ
- [新規] `engine/tests/cuda/sol_attn2_test.cpp` — FP32 参照対比精度テスト、Table 5/6 相当アブレーション、ABBA レイテンシベンチマーク
- [変更] `engine/cmake/backends/cuda.cmake` — `strata_pf_fp4` への追加および CTest ターゲット `sol_attn2_test` の登録

## 実装詳細
1. **Key Centering via Quantized Centroids (`sol_attn2_prepare_kv_kernel`, Eq. 4)**:
   - $B_k = 64$ ブロックごとに $\bar{K}_j = \text{Mean}(K_j)$ を計算し NVFP4 量子化重心 $\tilde{K}_j = \psi(\bar{K}_j)$ を生成。
   - 量子化済み重心 $\tilde{K}_j$ をデクオンタイズして差し引くことで残差 $\Delta K_j = K_j - \tilde{K}_j$ の丸め誤差を吸収し NVFP4 量子化。
   - 同時に値重心 $\bar{V}_j$ と、$P \cdot V$ の K=64 軸に直結する転置 NVFP4 $V_j^\top$ を生成。
2. **Single-Pass Online Softmax + Approximation as Smoothing (`sol_attn2_forward_kernel`, Eq. 1, 2, 5, 6)**:
   - オンチップで計算した coarse score $\tilde{S}_{ij} = \psi(Q_i)\tilde{K}_j^\top$ を (a) ルーティング判定 $\hat{s}_{ij} > \mu_i + \beta\sigma_i$、(b) 未選択ブロックの重心近似 $\tilde{S}_{ij} + \log B_k$ と $\tilde{V}_j$、(c) 選択ブロックの key-smoothing bias 復元、の 3 用途に同時再利用。
3. **Sol-Exp Direct NVFP4 Softmax (`sol_exp_pack2_e4m3_subnormal`, Eq. 7–11)**:
   - 16-key グループピーク $m_g = (\max_{t \in g} \Delta S_t + \tilde{S}_{ij})\log_2 e$ から SFU なしで UE4M3 グループスケール $\gamma_g = \text{clamp}(56 + 8\bar{m}_g, 8, 126)$ を算出（行オフセット $b = m_{\text{new}} - 6$ で $2^{-12}$ ダイナミックレンジをカバー）。
   - smoothing offset $\tilde{S}_{ij}$ をグループ切片 $\beta_{ij,g}$ に折りたたみ、$(\alpha, c_0) = (1.5, 6.95)$ による 1 FMA/要素 + `cvt.rn.satfinite.e4m3x2.f32` で直接 4-bit E2M1 パックワードを生成。
   - 同一の 4-bit 重みを分子・分母 (`RowSum`) で共有し厳密正規化を保持。

## 実行コマンド
1. `nvcc -std=c++20 -O3 -gencode=arch=compute_120a,code=sm_120a -use_fast_math --ptxas-options=-v -Xcompiler=/utf-8 -IC:\Dev\Strata\engine\include C:\Dev\Strata\engine\src\kernels\cuda\sol_attn2_sm120.cu C:\Dev\Strata\engine\tests\cuda\sol_attn2_test.cpp -o C:\Dev\Strata\build\sol_attn2_test\sol_attn2_test.exe`
2. `C:\Dev\Strata\build\sol_attn2_test\sol_attn2_test.exe`
3. `python C:\Dev\Strata\tools\check_no_ggml.py --sources`
4. `cl /nologo /std:c++20 /W4 /WX /c /IC:\Dev\Strata\engine\include C:\Dev\Strata\engine\src\kernels\cuda\sol_attn2_sm120_absent.cpp /FoC:\Dev\Strata\build\sol_attn2_test\sol_attn2_sm120_absent.obj`

## テスト・検証結果（事実のみ）
### 1. コンパイル & レジスタスピル (`ptxas --verbose`, CUDA 13.5, `sm_120a`)
- `sol_attn2_forward_kernel<128>`: `0 bytes stack frame, 0 bytes spill stores, 0 bytes spill loads`, 254 regs, 18,496 B smem
- `sol_attn2_forward_kernel<256>`: `0 bytes stack frame, 0 bytes spill stores, 0 bytes spill loads`, 255 regs, 42,048 B smem
- `sol_attn2_prepare_kv_kernel`: `0 bytes spill`, 40 regs, 6,144 B smem
- `sol_attn2_quantize_q_kernel`: `0 bytes spill`, 38 regs, 1,024 B smem
- `dense_fp16_tc_attn_kernel<128>` / `<256>`: `0 bytes spill`
- `sol_attn2_sm120_absent.cpp`: MSVC `/W4 /WX` 警告・エラー 0 件

### 2. クリーンルーム検証
- `python C:\Dev\Strata\tools\check_no_ggml.py --sources`: `0 problem(s)` (exit code 0)

### 3. 精度検証（RTX 5060 Ti SM120 vs FP32 CPU Exact Reference, H=4, Hkv=2, L=512）
| Case | Variant | Sparsity | rel-L2 | Cosine | Max Abs |
| --- | --- | ---: | ---: | ---: | ---: |
| D=128 causal | Dense FP16 TC | 0.0% | 0.00004 | 1.000000 | 0.00016 |
| D=128 causal | Keep-or-Drop (NoSm, NoApx) | 51.4% | 0.36394 | 0.950700 | 0.91151 |
| D=128 causal | Sol-Attn2 (Sm+Apx+SolExp 1.5,6.95) | 51.4% | 0.04160 | 0.999135 | 0.22754 |
| D=128 bidir | Keep-or-Drop (NoSm, NoApx) | 87.5% | 0.29743 | 0.990023 | 0.62188 |
| D=128 bidir | Sol-Attn2 (Sm+Apx+SolExp 1.5,6.95) | 87.5% | 0.02694 | 0.999641 | 0.06421 |
| D=256 causal | Keep-or-Drop (NoSm, NoApx) | 51.4% | 0.26354 | 0.970356 | 1.13784 |
| D=256 causal | Sol-Attn2 (Sm+Apx+SolExp 1.5,6.95) | 51.4% | 0.03737 | 0.999312 | 0.23047 |
| D=256 bidir | Keep-or-Drop (NoSm, NoApx) | 87.5% | 0.10471 | 0.997591 | 0.34461 |
| D=256 bidir | Sol-Attn2 (Sm+Apx+SolExp 1.5,6.95) | 87.5% | 0.02155 | 0.999774 | 0.04507 |

### 4. ABBA レイテンシ実測（NVIDIA GeForce RTX 5060 Ti, SM120, 16 GB）
| Shape (H=16, Hkv=2) | Dense FP16 TC | Sol2 0% (SolExp) | Sol2 ~80% (SolExp) | Sol2 ~90% (SolExp) | Prep(Q+KV) |
| --- | ---: | ---: | ---: | ---: | ---: |
| L=4096, D=128 causal | 2.905 ms | 1.228 ms (**2.37×**) | 0.462 ms (**6.29×**, sp 81.6%) | 0.395 ms (**7.36×**, sp 88.8%) | 0.140 ms |
| L=8192, D=128 causal | 11.332 ms | 4.671 ms (**2.43×**) | 1.696 ms (**6.68×**, sp 82.3%) | 1.354 ms (**8.37×**, sp 91.1%) | 0.254 ms |
| L=16384, D=128 causal | 45.131 ms | 18.268 ms (**2.47×**) | 6.520 ms (**6.92×**, sp 82.0%) | 5.037 ms (**8.96×**, sp 91.8%) | 1.289 ms |
| L=8192, D=256 causal | 33.666 ms | 11.301 ms (**2.98×**) | 5.373 ms (**6.27×**, sp 83.7%) | 4.516 ms (**7.45×**, sp 91.4%) | 0.383 ms |
| L=16384, D=128 bidir | 100.297 ms | 36.703 ms (**2.73×**) | 11.643 ms (**8.61×**, sp 85.4%) | 8.880 ms (**11.30×**, sp 95.0%) | 0.490 ms |

## 残留リスク・未検証範囲
- 実モデル重みによるエンドツーエンドの Golden-36 KLD / top-1 評価および `qsa_prompt_attn.cu`（ページド KV キャッシュ直結）への配線は未実施（今回は独立したクリーンルームカーネルと単体検証・ABBA 計測までを完了）。
- Phase 1 ルーティングは現在全 64 クエリ行で coarse score を計算しているため、論文 Eq. (2) の $\bar{Q}_i \tilde{K}_j^\top$（ブロック平均クエリ 1 行）へ縮約すれば、高スパース領域（80–90%）のレイテンシをさらに短縮できる余地がある。
- HIP / SYCL / Metal / フル CMake プリセット (`python tools/check`) は未実行（`cuda.cmake` のみの変更であり、非 SM120 は `sol_attn2_sm120_absent.cpp` を利用）。

## 次の推奨アクション
1. `qsa_prompt_attn.cu` または `q4lite/q4_attn.cu` の長文 Prefill パス（`L >= 4096`, `STRATA_SOL_ATTN2=1`）に `sol_attn2_sm120` を配線し、実モデルでの Golden-36 KLD / 針探し (NIAH) / エンドツーエンド Prefill tok/s を ABBA 計測する。
2. Phase 1 ルーティングを $\bar{Q}_i \tilde{K}_j^\top$ 化し、`cp.async` ダブルバッファリングを追加して 64K コンテキストでのさらなる高速化を図る。
3. 既存の Walsh-Hadamard 回転 (`kv_q4.cu` の `fwht256_kernel`) と組み合わせて、外れ値が強い実 LLM 層での 4-bit 量子化精度をさらに引き上げる。
