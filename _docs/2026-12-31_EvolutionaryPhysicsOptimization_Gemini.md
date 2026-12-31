# Hakua / Strata 異種 2GPU 進化的物理最適化・増分インストール 実装ログ

- 日付: 2026-12-31
- 実装AI: Gemini (Antigravity)
- 対象ワークスペース: `C:\Dev\g246-evo`（ベース `2ddc597c7` → `origin/main` `ce989bd52` へリベース後 `main` へプッシュ）
- 実機環境: NVIDIA GeForce RTX 3080 10 GB (`sm_86`, 760 GB/s 仕様 / 716.02 GB/s 実測) + NVIDIA GeForce RTX 5060 Ti 16 GB (`sm_120`, 448 GB/s 仕様 / 422.85 GB/s 実測)、同時持続読込帯域 **1,134.56 GB/s**（`715.39 + 419.17 GB/s`, 99.6% 線形スケール）、AMD Ryzen 5 5500F (6C/12T)、64 GB RAM、Windows 11、CUDA 13.5、MSVC 14.44

## 1. 概要・背景・要求

- 目的: Hakua/Strata の推論エンジンを、特定の重みファイルに過適合させることなく、実機異種 2GPU 環境の物理学的帯域上限（1,134.56 GB/s）へ近づける汎用進化的最適化を実施し、インストール済み統合版 `strata.exe`（Flash / Q4 両系統）への増分ビルド反映および `origin/main` へのコミット＆プッシュを完了する。
- 制約: モデル・量子化非依存の汎用最適化のみを採用。100% クリーンルーム維持、単体テスト・貪欲 ID パリティ検証・複数モデル横断 A/B 検証（`UD-IQ4_XS` 15.68 GB および `Cyber-Q4_K_M` 18.75 GB）を必須とする。

## 2. 前提・判断（適用 SOP / Skill・ブロッカー記録）

- 適用基準: `milspec-codex-standard`（MIL-STD-498 / MIL-HDBK-61A / MIL-STD-882E / NASA JPL Power of 10）、`SOP-Implementation-Start-Gate.md`、プロジェクト `AGENTS.md`。
- 事前読込ブロッカー記録: `C:\Users\downl\_docs\prompts\CLAUDE-FABLE-5.md` は本 PC 上に存在しなかったため、より厳格な PC 全体 MILSPEC/NASA 基準およびプロジェクト `AGENTS.md` に従って作業を継続した。
- 正式な MILSPEC 適合主張は行わない。

## 3. 変更対象ファイル

- [glimmer_pseudo_p2p.hpp](file:///C:/Dev/g246-evo/engine/src/glimmer/glimmer_pseudo_p2p.hpp): 融合 TP2 リデュース＋Post-RMSNorm＋Residual Add＋Pre-RMSNorm＋任意 Q8_1 量子化インターフェース `enqueue_tp_reduce_residual_rmsnorm()` を追加。
- [glimmer_pseudo_p2p.cu](file:///C:/Dev/g246-evo/engine/src/glimmer/glimmer_pseudo_p2p.cu):
  - SM70+ の `st.release.sys.global.u32` 直前にあった冗長な `__threadfence_system()`（1 ステップ 104 回の二重 PCIe ドレイン）を除去。
  - `spin_wait_u32()` の初期 256 反復をゼロスリープ高速ポーリング化（NASA JPL Rule 2 有界ガード `kMaxSpinIters` 維持）。
  - 単一 CTA 融合送受信カーネルを `1024` スレッドへ拡張。
  - `k_fused_tp_reduce_residual_rmsnorm_vec4<kBf16, kSpin>` を実装（`T == 1` は 1 CTA 完全融合、`T > 1` は 1 スレッド PCIe 待機 `k_wait_cur_seq<<<1, 1>>>`＋`T` CTA 並列融合で PCIe ポーリング競合を回避しつつ 52 回の `w.branch` グローバルメモリ往復を削減）。
- [glimmer_engine.cu](file:///C:/Dev/g246-evo/engine/src/glimmer/glimmer_engine.cu):
  - **ハイブリッド無デッドロック Windows TP2 + 2-GPU Per-Device CUDA Graphs**: 大きなイージープレフィル（`T > kMaxSoloVerify`）は WDDM 安全な Event-Ordered Pinned 転送を維持しつつ、デコード・検証（`T <= 64`）は 2-GPU 個別 CUDA Graph＋Pseudo-P2P へ復帰（`GLIMMER_EVENT_TP2=1` で従来経路へ切替可能）。
  - **Q8_1 プロトコル不整合デッドロック根絶**: オーナー／ピア双方で同一の決定論的述語 `tp2_layer_uses_q8()` を共有し、オーナー側で `!w.q8_1_valid` 時は送信前に自動量子化。
  - **Blackwell (`sm_120`) 向け 0 B オーバーヘッド 16 行 MMA インプレースタイリング展開**: `repack_model_tiled_sm86()` を `sm_120` へも展開（`GLIMMER_SM120_TILED=0` で無効化可）。`will_use_nvfp4_lt` / `will_use_mxfp8_lt` / `sm120_w2` / Section 4a FP8 プレフィルへ `!d_ptr_is_tiled(mat)` ガードを追加し、Section 4b-sm86 Scaled FP16-16F タイルプレフィルを `sm_120` タイル重みへ適用。
  - **汎用 VRAM 浪費解消（約 1.26 GiB 解放）**: `w.taps_local` 確保量を `5 * kMaxChunk * H`（520 MiB）→ 実際の最大利用幅 `5 * kMaxSoloVerify * H`（8.1 MiB）へ修正。<=11 GiB ボードを含む異種 2GPU 構成での自動 `kMaxChunk` 上限を `1024` に適正化。

## 4. 実行コマンド

```powershell
# 実機 2GPU 物理帯域・PCIe RTT 実測
nvcc -O3 -arch=sm_86 -gencode=arch=compute_86,code=sm_86 -gencode=arch=compute_120,code=sm_120 roofline_probe.cu -o roofline_probe.exe
.\roofline_probe.exe

# スタンドアロンビルド＆単体テスト
cmake -S C:\Dev\g246-evo\engine\src\glimmer -B C:\Dev\build-glimmer-evo-cand -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CUDA_ARCHITECTURES="86;120a" -DSTRATA_BUILD_TESTS=ON
cmake --build C:\Dev\build-glimmer-evo-cand --target strata-glimmer glimmer_protocol_tests glimmer_continuation_tests -j 4
C:\Dev\build-glimmer-evo-cand\glimmer_protocol_tests.exe
C:\Dev\build-glimmer-evo-cand\glimmer_continuation_tests.exe

# クリーンルーム検証
python C:\Dev\g246-evo\tools\check_no_ggml.py --sources --root C:\Dev\g246-evo

# インストール済み統合版 strata.exe (Flash / Q4) 増分ビルド
cmd.exe /c C:\Dev\evo-install-build\build_installed.cmd
```

## 5. テスト・検証結果（実測事実のみ）

- **単体テスト**: `glimmer_protocol_tests` 全 10 テスト PASS、`glimmer_continuation_tests` PASS。
- **クリーンルーム**: `check_no_ggml.py --sources` → `0 problem(s)`。
- **物理ルーフライン実測（`roofline_probe.exe`）**: RTX 3080 `716.02 GB/s`、RTX 5060 Ti `422.85 GB/s`、同時持続読込 **`1,134.56 GB/s`**。v0.20.2 Pinned Event RTT は 4.6 KB でも `98.63 µs/層`（52 層 `5.13 ms`）、262 KB で `292.03 µs/層`（`15.19 ms`）。
- **モデル 1 (`Muse-Glimmer-1.5-30B-CHiPS-Abliterated-UD-IQ4_XS.gguf`, 15.68 GB, 完全デフォルト設定, `--gpus 2 --ctx 8192 --kv q8_0 --temp 0`, 128 tok)**:
  - `t1` (T=1 純粋デコード): v0.20.2 `22.77 tok/s` (`avg_target=43.57ms`) → **Gen 2B `37.99 tok/s` (`avg_target=26.11ms`, +67%, 物理上限効率 50.2%)**
  - `chat_k7` (`draft-k=7`): v0.20.2 `28.02 tok/s` (`avg_target=67.28ms`) → **Gen 2B `85.95 tok/s` (`avg_target=34.22ms`, 3.07×, 128/128 貪欲 ID 完全一致 `6a7e5a5af6ad2e50`)**
  - `refactor_k15` (`draft-k=15`): v0.20.2 `87.36 tok/s` (`avg_target=61.78ms`) → **Gen 2B `91.81 tok/s` (`avg_target=41.53ms`, ターゲット 1.49× 高速化)**
  - `edit_k15` (`draft-k=15`+suffix): v0.20.2 `250.01 tok/s` (`avg_target=162.73ms`) → **Gen 2B `271.38 tok/s` (`avg_target=149.39ms`, 128/128 貪欲 ID 完全一致 `298f6bfa7aa82dcb`)**
  - VRAM 使用量（`chat_k7`）: `8.06 / 11.34 GiB` → **`7.64 / 9.11 GiB`（計 2.65 GiB 削減）**
- **モデル 2 横断 A/B 検証 (`Muse-Glimmer-1.5-30B-Cyber-Q4_K_M`, 18.75 GB, `draft-k=7`, 64 tok, 完全デフォルト設定)**:
  - v0.20.2: `52.95 tok/s` (`avg_target=58.77ms`, `avg_taps=17.10ms`)
  - **Gen 2B**: **`75.80 tok/s` (`avg_target=40.26ms`, `avg_taps=1.23ms`)** — デコード **+43.2%**、ターゲット **1.46×**、タップ転送 **13.9×** 高速化。

## 6. 残留リスク・未検証範囲

- HIP / SYCL / Metal バックエンドは本 Windows CUDA 環境では未ビルド・未検証（変更箇所は CUDA 専用の `glimmer_engine.cu` / `glimmer_pseudo_p2p.{hpp,cu}` に限定）。
- 既定の BF16 圧縮リデュースでは 52 層累積の微小丸め（1 ULP）により一部プロンプトで貪欲分岐が変わる場合がある。厳密 FP32 ビット一致が必要な場合は `GLIMMER_PSEUDO_P2P_FP32=1` を使用する。
- 既存の `sm_86` 向け `bw0 * 1.15` 係数および `attn_split` のさらなる最適化（Attention 層の高速 GPU 側への自動配分）は次フェーズの伸びしろとして残存。

## 7. 次の推奨アクション

- `sm_120` タイル有効時の `bw0 * 1.15` 補正の廃止および `attn_split` の帯域重視自動配分を次期進化世代として A/B 検証する。
- 長文脈（64K–128K）およびマルチターン継続セッションでの WDDM 安定性長期試験を実施する。
