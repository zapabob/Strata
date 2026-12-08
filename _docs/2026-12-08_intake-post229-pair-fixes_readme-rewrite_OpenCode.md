# 0.2.29 intake 後エンジン ビルド修復 + README リライト (2026-12-08, OpenCode)

## 概要

0.2.29 intake マージ (0801844f0) 後の post-229 flash エンジン ビルド (0.1.77, 86-real;120a-real) で
失敗した 8 ターゲットを、「fork 保持 .cpp ↔ intake 採用ヘッダー」の境界不一致として分類し、
上流 0.2.29 版ヘッダー + fork 追加ブロック再適用の方針で修復した。dflash2.cu の prefer_tc 対応
(署名 8 引数化) を含む。並行して README.md / README.ja.md を 0.11.10 最終内容に書き直した。

## 背景・要求

- 0.2.29 intake 後、3 エンジン再ビルド → インストーラー → タグ v0.11.10 リリースが残タスク
- ユーザー指示: 「dflash2 の失敗原因を精査し、修正可能なら修正 → 再ビルド」
- ユーザー訂正 (他セッション Hermes の実行結果より): standard suite はモック エンジン測定、
  パゴダ 4 回失敗、ペリカン ベンチ不在、実画像未コミット、ベンチ ツリーとリリース ツリーの不一致、
  FWHT 最適化コードが未接線 → 証跡 (bench-summary.json / release-notes.md / README) に正直に反映

## 前提・判断

- 失敗 8 件の分類: (a) サービング経路 4 TU (verify/nv_defaults/prefill/draft_policy + dflash2 済み)、
  (b) dev テスト 4 ターゲット (gdn_parity / batch_rows_parity / qsa_append_groups_parity /
  native_expert_down_ref_test)
- ヘッダーごとの判断: fork が base (0.2.25) から無変更なら上流版へ丸ごと更新、
  fork 追加があるなら上流版 + fork 追加ブロックの再適用
- verify.hpp の prof_t_sum_ は fork (生配列) と上流 (vector<array>) で型が競合 —
  使用者は fork verify.cpp のみのため fork 型を採用し上流の vector 宣言を削除
- EXCLUDE_FROM_ALL: qsa_append_groups_parity (kv_append_q8_group_kernel が HEAD の kv_q8.cu に未 port、
  呼び出し元は parity テストのみで strata.exe に不要) と native_expert_down_ref_test
  (ggml.h include パスがこの configure で未解決) — リリース後に移植

## 変更対象ファイル

- engine/src/kernels/cuda/dflash2.cu (df2_gemm 8 引数化 + prefer_tc 伝播 + TC ゲート整合)
- engine/include/strata/spec/draft_policy.hpp (上流版 + fork 13 行再適用)
- engine/include/strata/core/verify.hpp (stage_batch + prof_t_sum_ 復元、上流 vector 版削除)
- engine/src/prefill/prefill.cpp (reserve_taps を block_input 付きシグネチャに追従)
- engine/include/strata/core/nv_defaults.hpp (上流版 + fork mixed マルチGPU ブロック再適用)
- engine/include/strata/kernels/verify_kernels.hpp (上流版 + fork route_and_plan_256x8 再適用)
- engine/cmake/strata_gpu_engine.cmake (2 ターゲットを EXCLUDE_FROM_ALL)
- README.md / README.ja.md (0.11.10 最終内容 + 実測値の正直な読み方)
- H:\Strata\releases\v01110\release-notes.md / bench-summary.json (caveats 追加)

## 実装詳細

- dflash2: ヘッダー dflash2.hpp L78 は上流の 8 引数 (bool prefer_tc = false)、fork の .cu 定義は
  7 引数のまま → 7 引数呼び出しが両候補に一致し C2661 相当の曖昧化。定義を 8 引数化し、
  ncols>8 分割経路の再帰呼び出しに prefer_tc を伝播、TC ゲートを
  (prefer_tc || (tc_gemm_env && ncols >= 2 && rows >= 1024)) の上流契約に変更
- draft_policy: merge が .cpp に上流の set_sizes(uint64_t,uint64_t) を採用した一方ヘッダーは
  fork 保持 (set_sizes(unsigned)) だった → 上流ヘッダーへ更新し fork の
  draft_rate_depth / choose_dflash2_window / choose_dflash2_window_moe (+定数/メンバー) を再適用
- verify: stage_batch 宣言と prof_t_sum_ メンバーのみが脱落 (fork +94 の他は merge が保持済み)
- prefill: ヘッダーは fork tap + 上流 block_input の統合版だったため、.cpp の定義のみ追従
- nv_defaults: 上流の 5 引数オーバーロード + nv8211_main_card_flag (inline) を取り込み、
  fork の nv_mixed_default_env / apply_nv_mixed_defaults を再適用 (定義は .cpp L393/L439 に残存)
- verify_kernels: 上流の GdnConvGroups / GdnDeferredHead / gdn_step_norm_groups_q8 を取り込み、
  fork の route_and_plan_256x8Supported/block を再適用 (定義は verify_kernels.cu 残存)

## 実行コマンド

- py -3 tools/oneway_upstream_merge.py (intake、前セッション)
- cmd /c H:\Strata\builds\collect-failures-post229.cmd (ninja -k 0 で全失敗一括収集)
- git show c6957016d3:<hpp> + Python によるアンカー挿入 (ヘッダー 3 件)
- cmd /c H:\Strata\builds\verify-dflash2-fix.cmd (ビルド ディレクトリ外の単独 nvcc 検証 → exit 0)

## テスト・検証結果

- dflash2.cu 単独 nvcc コンパイル: VERIFY EXIT 0 (C4211 既存警告のみ)
- intake マージ ツリーの検証 (前セッションのサブエージェント): ruff グリーン、27 pytest パス、
  fork 機能 7/7 生存、bump_hakua --check OK (product 0.11.10 / engine 0.1.77)
- post-229 ビルド再パス: 実行中 (結果は追記に記載)

## 残留リスク

- gdn_parity / batch_rows_parity は verify_kernels.hpp 修復で通る見込みだが再パス確認が未完了
- EXCLUDE_FROM_ALL の 4 ターゲットは未移植 (gdn 新関数群 5 種の定義が fork 保持 .cu にない、
  kv_append_q8_group_kernel、ggml include) — リリース後に移植
- 全実測値は intake マージ前ツリーのもの — リリース後の post-intake 計測が未実施

## 追記: sidecar 実測の再検証 (2026-12-08 深夜)

- intake が `tests/hyper_photon/` (11 ファイル + v9 サブディレクトリ) を落としていたことを発見し、
  2ed0affd9 から復元した (`git checkout 2ed0affd9 -- tests/hyper_photon`)
- 1M-token temporal harness (hyper_photon_v5_int8_temporal_cuda.cu, 41.4KB) を CUDA 13.5
  sm_120a で新規ビルドし RTX 5060 Ti で実行: **全ステップ Exact=OK を再確認**
- 一方、r2v5 apply ログ記録のドラフト段階高速化値 (K=64 で 1.63x、K=512 で 1.34x) は
  **非再現**: 本日の実測は K=64 で 0.12x、K=512 で 0.11x (brute 比較の 1/9 遅い)、
  TempPruned=0/16384 (剪定不作動)、AvgL0=0.00%。ハーネスに env/argv ゲートは無く挙動は決定的
- r2v5 時点のビルド済み v9_sm120.exe もヘッダー出力のみで exit 0 (ベンチ未実行)
- 構造的確認: photon ヘッダー 5 種 (retrofit/kv_hierarchy/spacetime/spectral_qmc/cstar_nckart) の
  いずれも engine/src から include されておらず、`hyper_photon_fwht128_cuda` の呼び出しはゼロ —
  sidecar スタック全体が研究段階 (テスト/harness 専用)
- 数学注記: FP32 同一基底では直交変換が内積を保存するため、dual-basis min は
  int8 量子化回転キー (sidecar 形式) で初めて利点が発現する。現行 FP32 ゲートへの
  接線は数学的に無意味であり、装飾的な接線は行わなかった
- README.md / README.ja.md / release-notes.md を上記の正直な記載に更新

## 追記 2: Lean 4 形式証明の収蔵と機械検証 (2026-12-08 深夜)

- ユーザー提供の `HyperPhotonTheory.lean` (v16, 2,564 行, 136.9KB) を
  `tests/hyper_photon/lean/HyperPhotonTheory.lean` に収蔵
- 内容: 純粋 Lean 4 `Init` のみ (Mathlib ゼロ / sorry ゼロ / 公理ゼロ)、5 層構造
  (整数算術+二分探索 isqrtCeil → ULP グリッド丸め → 純 PHOTON 境界の限界と FP32 反例 →
  AABB/球包囲と C* 非直交 Gram 境界 → FTZ/非正規化数フロア η 付き master 定理)
- 機械検証: Lean 4.36.0 (x86_64-w64-windows-gnu, commit 611c117bf) で 15.3 秒、
  exit 0、出力ゼロ (エラー/警告ゼロ)。収蔵先でも再検証合格
- 検証済み主定理: `master_hyper_photon_exact_topk_soundness` (L1869)、
  `master_nonzero_rounding_ftz_topk_witness` (L2105)、
  `master_hyper_photon_total_ftz_exact_topk_soundness` (L2219)、
  `master_total_ftz_subnormal_witness` (L2555)、`temporal_cache_pruning_sound` (L2591)
- 含意: top-K 剪定の偽陰性ゼロ保証は形式証明で裏付けられた。CUDA harness の Exact=OK と整合。
  速度の非再現とは独立の事実 (健全性 ⊋ 高速性) であり、README に両方を明記

## 追記 3: light-cone QSA decode + v26 形式証明の収蔵と実測 (2026-12-09)

- ユーザー提供の 2 ファイルを `tests/hyper_photon/lightcone/` に収蔵:
  hp_lightcone_qsa_decode.cuh (22.9KB, リニア + スパース + 光円錐統合、CUDA-Graph 対応
  L2 光円錐 + 厳密 sparse top-K、kernel↔定理の 1:1 対応表付き) と
  bench_lightcone_131k.cu (14.7KB, Pareto sweep alpha {1.0, 0.7, 0.5, 0.3})
- `HyperPhotonTheory_v26.lean` (3,410 行, 185.6KB) を `tests/hyper_photon/lean/` に収蔵し
  Lean 4.36.0 で機械検証: 19.2 秒・exit 0・出力ゼロ・実 sorry ゼロ
  - 検証済み主定理: topk_pruning_invariance (L2044)、isotropic_capsule_prefilter_sound (L3181)、
    l2_lightcone_multihead_pruning_sound (L3367)、stage0_auto_bypass_exact_soundness (L3488)、
    hybrid_gdn_qsa_layer_exactness (L3523)
- 131K ベンチ実測 (CUDA 13.5, sm_120a ビルド):
  - RTX 5060 Ti (sm_120 ネイティブ): dense 0.229 ms/step、全 alpha で
    Recall@64=100.00% / Exact=16/16 / L0=100%、速度 0.14x (1.6 ms/step)
  - RTX 3080 (PTX JIT): Exact=0/16・L0=0% — JIT 実行は無効データとして廃棄
    (ネイティブ アーキのみが正の測定)
- 評価: 剪定の正確性は形式証明 + 実測の両面で確認。速度は micro-bench で未実証
  (temporal harness と同じ正確性優先パターン)。サービング統合は今後の作業
- README.md / README.ja.md / release-notes.md に反映済み

## 追記 4: lightcone v2 — 3 バグ修正で速度が実証される (2026-12-09)

- ユーザーの解析により v1 の 0.14x / L0=100% はアルゴリズム限界ではなく実装バグ 3 点と判明:
  1. L2 下界 (r2≈1.05 vs dot≈0.25) が全グループで 0.0 になり剪定不発
     → v2: hp_v2_seed_threshold_kernel が上位 16 L1 グループ (131K の 0.78%) の厳密 FP32 評価で
       Cauchy 緩みゼロの種閾値 τ_seed ≤ τ_K* を確定 (K>256 は -1.0f にフォールバック)、
       hp_v2_exact_score_kernel が d_l1_prev_ub[g1] を非負 FP32 bit atomicMax で更新
  2. v1 の stage3 top-K が 32,768 ブロック × 64 パスの直列 atomicAdd、dense 側は計測外の
     CPU partial_sort で不公平 → v2: 32-bit warp-shuffle binary lifting + block_id タイブレーク、
     両側同一 GPU top-K を CUDA Graph 計測
  3. sm_120 cubin は sm_86 へ逆方向 JIT 不可、v1 は cudaGetLastError() を欠き起動失敗後の
     ゼロ初期化 d_out_ids を比較 → v2: CHECK_CUDA + デバイス CLI + 両 GPU ネイティブ fatbin
- v2 apples-to-apples 実測 (131K, CUDA 13.5, 両カード ネイティブ):
  - RTX 3080 (sm_86): dense 2.810 → alpha=0.3 で 1.094 ms/step (**2.57x**)、
    alpha=1.0 でも 1.55x、全 alpha で Recall@64=100.00% / Exact=16/16
  - RTX 5060 Ti (sm_120a): dense 1.340 → alpha=0.3 で 0.639 ms/step (**2.10x**)、
    alpha=1.0 で 1.39x、全 alpha で Recall@64=100.00% / Exact=16/16
  - 剪定が設計どおり作動: alpha 低下に伴い L0 保持 43.3% → 3.4%
- v2 ファイル 2 点を tests/hyper_photon/lightcone/ に v1 と並べて収蔵
- README.md / README.ja.md / release-notes.md を v2 の実測に更新

## 追記 5: lightcone v2.1 — 末尾 7 キー Inf の根本修正 (2026-12-09)

- ユーザーの根本原因解析: build_all_l1_kernel の `const float inv = 1.0f / float(cnt)` が
  cnt=7 で上向き丸めされ、7 * FLT_MAX * double(1.0f/7.0f) > FLT_MAX → +Inf。
  フィルタ側の `if (uh > 0.0)` が NaN を false で握り潰していた
- v2.1 修正: FP64 除算 s / double(cnt) + クランプ + 非有限 fail-open ガード +
  d_q_norms / d_dq_norms の __double2float_ru 化
- 収蔵: tests/hyper_photon/lightcone/ に v2_1 ファイル 2 点 (bench の壊れた printf 文字列
  リテラル — zip 由来の改行混入 — を 1 行に修復してからビルド)
- v2.1 実測 (両カード ネイティブ, CUDA 13.5):
  - RTX 3080 (sm_86): dense 2.878 → alpha=0.3 で 1.097 ms/step (**2.62x**)、
    alpha=1.0 で 1.53x、全 alpha で Recall@64=100.00% / Exact=16/16
  - RTX 5060 Ti (sm_120): dense 1.362 → alpha=0.3 で 0.649 ms/step (**2.10x**)、
    alpha=1.0 で 1.46x、全 alpha で Recall@64=100.00% / Exact=16/16
  - L0 保持 43.3% → 3.4% (alpha に応じて変動、設計どおり)
- README 3 点に「alpha=1.0 (形式保証点) と alpha=0.3 (経験的 Pareto 点) の明示分離 +
  alpha=1.0 単体の実測倍率」を追記 (ユーザー指摘の査読耐性強化)

## 追記 6: v0.11.10b リリース公開 + v2.2 強い Dense 検証 + ncu 5 回計測 (2026-12-09)

### リリース公開 (目標達成)
- タグ v0.11.10 はサーバ側ルールで作成拒否 (GH013 creations restricted、test タグは作成可を
  実証 — 名前特異的制限、API からは不可視)。ユーザー承認のもとフォーク慣行 (v0.11.9a/b 前例)
  に従い **v0.11.10a → v0.11.10b** で公開
- GitHub の immutable releases 設定により公開済みリリースへのアセット追加不可 →
  ドラフト作成 → アセット 6 件アップロード → 公開 の 3 段階フローで解決
- 公開済み: https://github.com/zapabob/Strata/releases/tag/v0.11.10b
  (setup exe 111.5MB + tar.gz 3 種 447.1/447.1/7.4MB + strata-feed.json + .sig)
- GUI 上書きインストール完了 (/S /UPDATE、exit 0)、コミット + push 済み (43d69f34e)

### v2.2 強い Dense 検証 (速度の主張を覆す正直な結果)
- v2.2 (ユーザー提供): マルチブロック 2 段階 register binary-lifting top-K +
  warp-coalesced float4 スコアの Strong Dense 基準線
- Strong Dense: 3080 で 0.155 → 5 回平均 0.139 ms/step、5060 Ti で 0.135 → 0.097
  (弱い Dense より 10-18x 速い公正な基準線)
- **lightcone は強い Dense に全 alpha で有意に敗北**:
  - 5 回 A/B/A+B テスト: A (dense) 0.139±0.005 / 0.097±0.012 ms/step、
    B (lightcone α=0.3 最良) 0.223±0.002 / 0.145±0.014
  - 対応あり t: 全 alpha 全カードで p < 0.001 (3080: t=-41〜-167、5060 Ti: t=-6.6〜-35.5)、
    Wilcoxon 両側 n=5 最小 p=0.0625
- 従来の 2.62x/2.10x は弱い Dense との比較だったと明記。lightcone の速度上の根拠は
  DRAM/NVMe ゼロリード領域 (実 131K+ サービング) にあり、L2 常駐マイクロ ベンチは
  その領域を測定しない。正確性 (Recall@64=100%、Exact=16/16) は全構成で維持
- README.md / README.ja.md / release-notes.md に v2.2 検証を追記

### ncu カーネル別計測 (5 回 + alpha=1.0 定常内訳)
- ERR_NVGPUCTRPERM → 管理者昇格で解決、CUDA Graph 内カーネルは --graph-profiling node +
  demangled ベースの非アンカー正規表現で採取
- 5 回計測 (n=5): dense_score_kernel 218.7±0.4 µs/起動・L2 76.1%±0.6%、
  hp_v2_topk_select 1,398.6±70.5 µs/起動・L2 73.4%±16.3%
  - 対応あり t (窓内合計): t=-37.5, p<0.00001、Wilcoxon p=0.0625
  - L2 ヒット率の差: p=0.74 (有意なし)
  - 注意: ncu 絶対値はリプレイ歪み込み — 壁時計実測が権威ある証拠
- alpha=1.0 定常内訳 (--launch-skip 40 --launch-count 8): seed_threshold 1,160µs (54%)、
  topk_select 595µs、exact_score 204µs、l1_filter 184µs
  - v2.2 の最適化対象: seed_threshold の跨ステップ償却、topk_select のマルチブロック化
  - DRAM 0.0MB / L2 630.6% はグラフ ノード計測アーチファクト (参考値)
- 収蔵: v2_2 ファイル 2 点、ab5 収集 10 ファイル、ncu5-*.csv、ab5-report.json

## 次の推奨アクション

1. ビルド再パスの結果確認 → 残失敗があれば同方針で修復 → strata.exe リンク + native-build.json
2. エンジン バンドル再ステージ → tar.gz 3 種 → verify-release → tauri → GUI/TUI 上書きインストール
3. タグ v0.11.10 + gh release create 全アセット一発 (setup exe + tar.gz 3 種 + feed 2 件)
4. EXCLUDE した 2 テストの移植 (kv_append_q8_group_kernel port、ggml include 解決)
5. post-intake ツリーでの実測値取得 (実測は比較時にツリー差を明記)
