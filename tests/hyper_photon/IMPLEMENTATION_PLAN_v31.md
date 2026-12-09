# **HYPERPHOTON 技術実装計画書（形式証明 v31 準拠）**

# **1\. 文書概要・形式証明の位置づけ**

* **対象システム**: `zapabob/Strata` 推論エンジン（公式PR: `Niko1221/Strata#8925`、クリーンワークツリー `H:\Strata\wt-benchmark-clean`）における長文脈スパースアテンション・回転量子化KV・mHC超接続統合スタック「HYPERPHOTON」  
* **作成日**: 2026年12月9日  
* **形式証明ベースライン（真であることを確認済み）**:  
  * 成果物: [HyperPhotonTheory\_v31.lean](https://drive.google.com/file/d/1DdpvpR9kapf2r2KS53kdztk-6NHCKRWy/view?usp=drivesdk)（4,240行 / 224,316 bytes / SHA-256: `6c0b6afd2e3efb8b241969195d22132a4eae2cbe638291eb461ae7dcd4773777`）  
  * 検証環境: Lean 4.36.0（Pure Lean 4 Core `Init` のみ、Mathlib不使用、`sorry` 0件、大域 `axiom` 0件、0 error / 0 warning で完全通過）  
  * 関連バンドル・申し送り書: [hp\_v2\_3\_full\_bundle.zip](https://drive.google.com/file/d/1OiJvP_vjNZUcqAwhN3vEgzMgre1eYomT/view?usp=drivesdk)（SHA-256: `34476e7fb0c49a4dfcd4adc1881019178457d45f36e321af3be1ec59a8bbcb75`）、[HANDOVER\_GPTPRO\_20261209.md](https://docs.google.com/document/d/1h97DLlOVLLIPSNeCKiUIrbTdc0-qrJQwolqYpU7lHSU/edit?usp=drivesdk&ouid=104994314691369701393)  
* **科学的厳密性と境界宣言**:  
  * 本計画書では、Lean 4.36.0 により機械検証された「数学的不変条件（厳密 Top-K 保存、IEEE-754 丸め＋FTZ 誤差閉包、方向性光円錐プルーニング健全性、mHC 二重確率多面体のエネルギー非拡大性）」を\*\*実装契約（Formal Specification Contract）\*\*として定義する。  
  * 一方、ハードウェア帯域に依存する性能優位領域（VRAM常駐 vs PCIeオフロードのクロスオーバー境界）は形式証明の対象外とし、実機ベンチマークおよび自動バイパス制御（`stage0_auto_bypass_exact_soundness`）によって制御する。

# **2\. 形式証明（Layer 1〜9）と実装契約の1対1対応マトリクス**

| レイヤー | 検証済み中核定理（HyperPhotonTheory\_v31.lean） | 強制されるC++・CUDA実装契約 | 対応反例・回帰ガード |
| :---- | :---- | :---- | :---- |
| Layer 1（IEEE-754 丸め・FTZ・Higham内積誤差） | `ieee754_total_rounding_law`, `rounded_dot_total_higham_bound` | FP32/FP64 累積誤差およびサブノーマル FTZ 誤差 η を明示的マージンとして上限評価に加算。`v2.3` の `dot_vc` では桁落ち上界 `2·D·u64·(‖q_curr‖+‖q_prev‖)·‖c1‖` を適用。 | `fwht_fp32_counterexample_and_recovery` |
| Layer 2–3（FWHT直交変換・幾何上界・非直交Gram閉包） | `butterfly_trace_total_higham_bound`, `geomUpperBound_sound`, `cstar_centered_group_upper_bound_sound` | クラスタ中心 `c` と半径 `R` による厳密幾何上界を保証。回転後の内積誤差はバタフライ段数 `m` のトレースから導出。 | `photon_needle_dilution`, `photon_needle_false_pruning` |
| Layer 4–6（厳密Top-K保存・O(1)/O(D)前計算閉包） | `master_hyper_photon_total_ftz_exact_topk_soundness`, `topk_pruning_invariance`, `master_hyper_photon_O1_precomputed_exact_topk_soundness` | 上界が現在の k 番目スコア未満のクラスタのみを安全に枝刈り。枝刈り前後で厳密 Top-K 集合が不変であることを保証。 | `master_nonzero_rounding_ftz_topk_witness`, `master_O1_precomputed_witness` |
| Layer 7（マルチヘッドReLU L2光円錐・Stage 0自動バイパス） | `l2_lightcone_multihead_pruning_sound`, `stage0_auto_bypass_exact_soundness`, `hybrid_gdn_qsa_layer_exactness` | 複数ヘッド H の和における FTZ 誤差は必ずヘッド数 H 倍でスケール。VRAM常駐レジームでは Stage 0 自動バイパスで密計算へフォールバックし厳密性を維持。 | `multihead_ftz_missing_H_counterexample` |
| Layer 8（方向性時間ベクトル光円錐・自己回帰GDN/QSA整合） | `time_vector_dot_decomp`, `directional_time_vector_lightcone_pruning_sound`, `spacetime_gdn_qsa_autoregressive_exactness` | 時刻間差分 `v = q_curr - q_prev` を符号付きで分離し、等方性球面バウンドより厳密にタイトな方向性光円錐上界を構成。 | `reluInt_signed_drop_counterexample`, `isotropic_vs_directional_time_vector_counterexample` |
| Layer 9（Qwen4 mHC Birkhoff二重確率多面体・有限Sinkhorn） | `doubly_stochastic_stream_sum_conserved`, `approx_doubly_stochastic_schur_energy_bound`, `mhc_L_layer_energy_bound`, `identity_mhc_exact_preservation`, `mhc_time_vector_drift_nonexpansive` | n ストリーム混合行列 P を Birkhoff 多面体上に拘束し、L 層合成エネルギーを `(S+ε)^(2L)` 以内に封じ込め。単位行列 `idMat` による関数保存初期化と、Layer 8 時間ベクトルドリフトの非拡大性を担保。 | `unconstrained_hc_norm_explosion_counterexample`, `finite_sinkhorn_nonexpansive_violation_counterexample` |

# **3\. 4トラック統合アーキテクチャ設計**

## **Track A: Light-Cone v2.3 デコード選択エンジン（Layer 7–8）**

* **実装ファイル**: `engine/include/strata/kernels/hp_lightcone_qsa_decode_v2_3.cuh`, `engine/include/strata/kernels/hp_lightcone_bridge.hpp`, `engine/src/kernels/cuda/hp_lightcone_bridge.cu`, `layer.cpp`, `layer.hpp`  
* **実行パス設計**:  
  * `STRATA_HP_LIGHTCONE=1` 環境変数ゲート（デフォルト OFF 時は既存パスとバイト同一）。  
  * `QsaState.hp_lc_state` に前ステップのクエリ状態および L1 クラスタメタデータを保持し、第 3 分岐として lightcone 選択を実行。選択 ID を D2D 転送で既存 `topk_512` 契約へ引き渡し、KV resolve 以降は完全無変更。  
  * Tier 0（自動バイパス判定）→ Tier 1（方向性時間ベクトル光円錐プルーニング）→ Tier 2（残存クラスタの厳密展開、`kHp23StepBlockWidth` と `token_width` を明示分離）。

## **Track B: SAW-INT4 Fused Rotated KV キャッシュ（Layer 2–4）**

* **実装ファイル**: `hp_saw_int4_kv_rot.cuh`（`hp_v2_3_full_bundle.zip` 収録、ホスト検証済み）  
* **実行パス設計**:  
  * ワープ内レジスタ完結型 FWHT-128 / FWHT-256 変換＋INT4 パッキング＋デコード時 O(1) クエリ回転＋CUDA Graph 対応。  
  * 監査で修正済みの安全ガード：オンラインソフトマックスでの `-Inf - (-Inf) = NaN` 回避および非有限値サニタイズ。  
  * ホスト C++17 敵対的テストで FWHT 対合誤差 ≤ 4.77×10^-7、外れ値 MSE を 1.7 倍低減（0.0309 → 0.0177）することを確認済み。

## **Track C: Qwen4 mHC（Manifold-Constrained Hyper-Connections）統合（Layer 9）**

* **形式証明に基づく設計原則**:  
  * 無制約 Hyper-Connections は 1 層あたり 4 倍のノルム爆発を起こし得る（`unconstrained_hc_norm_explosion_counterexample`）。  
  * 厳密二重確率行列（Birkhoff 多面体）はストリーム和を保存し、エネルギー非拡大性を満たす（`doubly_stochastic_nonexpansive`）。  
  * 実装上の有限反復 Sinkhorn-Knopp は厳密非拡大性を破り得る（`finite_sinkhorn_nonexpansive_violation_counterexample` で 242 \> 200 を構成）ため、反復残差 ε を明示管理し Schur エネルギー上界 `‖PX‖_F² ≤ (S+ε)²‖X‖_F²` で監視する。  
  * 既存 1 ストリーム重みからの移行時は `idMat`（単位行列頂点）で初期化し、推論挙動を完全保存する（`identity_mhc_exact_preservation`）。  
  * `mhc_time_vector_drift_nonexpansive` により、mHC 混合は時間ベクトル差分 `q_curr - q_prev` のエネルギーを増幅しないため、Layer 8 光円錐の枝刈り効率と完全整合する。

## **Track D: 1M コンテキスト変換・ハイブリッドオフロード設計**

* **設計文書**: `1M_CONTEXT_CONVERSION_ARCHITECTURE.md`（`hp_v2_3_full_bundle.zip` 収録）  
* **基本方針**: GDN（線形再帰）層と QSA（スパース注意）層のハイブリッド構成に対し、VRAM 常駐帯域を超える長文脈 KV をホスト DDR4 側へ階層配置し、PCIe Gen3（\~2.9 GB/s）帯域ボトルネックを Layer 8 光円錐の厳密枝刈り＋SAW-INT4 圧縮で突破する。

# **4\. 実機検証済みベースラインと 2 レジーム運用基準**

* **実機環境（@Taile4f666）**: Ryzen 5 4500 (6C/12T) / 48 GB DDR4 / RTX 5060 Ti 16 GB (`sm_120`, 32 MB L2, 448 GB/s) \+ RTX 3080 10 GB (`sm_86`, 5 MB L2, 760 GB/s) / PCIe Gen3 \~2.9 GB/s / CUDA 13.5  
* **2 レジーム実測比較表**:

| レジーム | 条件 | Strong Dense | Light-Cone v2.3 | 倍率・判定 | 厳密性 |
| :---- | :---- | :---- | :---- | :---- | :---- |
| VRAM 常駐（pcie=0） | 131K / 16 MiB | RTX 3080: 0.139 ± 0.005 msRTX 5060 Ti: 0.097 ± 0.012 ms | 0.28〜0.41x（オーバーヘッド優位） | **Strong Dense 採用（Stage 0 自動バイパス）** | Exact \= 16/16 |
| PCIe オフロード（pcie=1、サービング等価） | `alpha=1.0`（Lean 認定ビット完全一致） | 6.0 ms | 0.53〜0.87 ms | **RTX 3080: 10.35x / RTX 5060 Ti: 11.35x** | Exact \= 16/16 (Recall@64 \= 100.00%) |
| PCIe オフロード（pcie=1、サービング等価） | `alpha=0.3` | 6.0 ms | 0.85〜0.87 ms | **RTX 3080: 6.92x / RTX 5060 Ti: 7.03x** | Exact \= 16/16 (Recall@64 \= 100.00%) |

* **KV 回転（`STRATA_KV_ROT=1`）およびホスト監査ベースライン**:  
  * `v2-AD trunk40` 131K ベースライン: 約 73.4 tok/s（TTFT 59 ms）。`STRATA_KV_ROT=1` はコールド R1 2.5 tok/s（TTFT 44.6s）→ R2–R3 5.1 tok/s → 定常 R4–R5 48.3–52.3 tok/s（約 30% オーバーヘッド）、針回収 R1 完全一致（prefill 210.7 tok/s）。262K 標準スイート完了済み。  
  * ホスト C++17 敵対的テスト（`g++ -O2 -std=c++17 -frounding-math`）7/7 PASS：0/3200 違反、方向性上界が 3200/3200 クラスタ（100.0%）で等方性上界より厳密にタイト。

# **5\. フェーズ別実装ロードマップ（Phase 1〜5）**

* **Phase 1（完了）: 形式証明 v31 確立・敵対的監査・マイクロベンチマーク**  
  * **達成内容**: `HyperPhotonTheory_v31.lean` Lean 4.36.0 完全通過、`hp_v2_3_full_bundle.zip` 作成・7/7 テスト通過、RTX 3080 / RTX 5060 Ti での 2 レジーム境界および PCIe 10.35x / 11.35x 実証、`zapabob/Strata` `main=3f079bcfe` および `Niko1221/Strata#8925=a9d279bca` 反映。  
  * **Exit Criteria**: Lean 検証で `sorry` / `axiom` が 0 件であり、全反例モデルが期待通り反例を構成すること。  
* **Phase 2（進行中・現在地）: Strata 実サービング配線と A/B 検証**  
  * **現状**: `hp_lightcone_bridge.hpp/.cu`、`layer.cpp`（`STRATA_HP_LIGHTCONE=1` ゲート）、`layer.hpp`、CMake 登録および増分ビルド完了。`strata.exe`（PID 24544、約 12.50 GB）稼働中。  
  * **Exit Criteria**:  
    1. 同一入力での `ids` 同等性（`topk_512` 対比 Exact 100%）。  
    2. `STRATA_HP_LIGHTCONE=1` on/off 実サービング A/B（VRAM 常駐での自動バイパス無劣化＋PCIe オフロードでの実効 tok/s 改善）。  
    3. `Niko1221/Strata#8925` への結果追記。  
* **Phase 3（次フェーズ）: SAW-INT4 Fused Rotated KV の Strata 本番統合**  
  * **実装方針**: `hp_saw_int4_kv_rot.cuh` を Strata の KV 書込・QSA デコード経路に統合し、現状約 30% の `STRATA_KV_ROT=1` 定常オーバーヘッドをワープ内レジスタ FWHT＋CUDA Graph で圧縮。  
  * **Exit Criteria**: 131K / 262K 針回収 100% 維持、TTFT 悪化要因（コールドパス）の切り分け完了、および定常オーバーヘッド 10% 未満の達成。  
* **Phase 4: Qwen4 mHC（Layer 9）ランタイム監視と 1M コンテキスト統合**  
  * **実装方針**: Qwen4 35B-A3B 等の mHC 層に対し、Sinkhorn-Knopp 反復残差 ε の軽量テレメトリと Schur 上界 `(S+ε)²` 逸脱検知を実装。Layer 8 光円錐＋SAW-INT4＋PCIe 階層 KV を統合した 1M コンテキスト検証を実施。  
  * **Exit Criteria**: 1M コンテキストでの OOM 回避、`mhc_time_vector_drift_nonexpansive` と整合する時間ドリフト安定性の確認、needle 再現率 100.00%。  
* **Phase 5: 公式 PR マージ準備・対外技術報告・論文ドラフト確定**  
  * **実装方針**: `Niko1221/Strata#8925` の最終整理、富士通 PHOTON チーム（市川雄馬氏）向け `v2.3`＋`v31` 続報提出、`PAPER_DRAFT_AND_PR8925_REPORT.md` の最終化。  
  * **Exit Criteria**: PR の CI パス、外部チームからの受託検証完了、査読用論文ドラフトの完成。

# **6\. 品質保証・CI ゲート・リスク管理**

## **Strata 必須 CI ゲート**

* `tools/check_cuda_spills.py`: レジスタスピル（Local Memory 溢れ）0 を強制。  
* `tools/check_no_ggml.py` / `tools/check_no_mmq.py`: 外部禁止ランタイム依存の完全排除を保証。  
* `tools/check_isa_guard.py`: ターゲット GPU アーキテクチャ（`sm_86`, `sm_120` 等）の互換性を検査。

## **形式証明の反例をそのまま回帰テスト化**

* `multihead_ftz_missing_H_counterexample` に対するガード: マルチヘッド誤差マージンにおいてヘッド数 H 係数が欠落していないことを単体テストで検証。  
* `reluInt_signed_drop_counterexample` に対するガード: 方向性時間ベクトル内積の符号付き分解を絶対値展開へ誤変更するリグレッションを検出。  
* `finite_sinkhorn_nonexpansive_violation_counterexample` に対するガード: Sinkhorn 反復不足による ε 増大時に Schur 上界警告が発火することを検証。

## **運用リスクと緩和策**

* **ビルド競合・GPU リソース競合**: 並行ビルドや複数サービングの同時起動を禁止し、単一クリーンワークツリー（`H:\Strata\wt-benchmark-clean`）上でプロセス排他制御を行い順次計測する。  
* **VRAM 領域での過剰枝刈りオーバーヘッド**: `stage0_auto_bypass_exact_soundness` に基づき、VRAM 常駐時は自動で Strong Dense を選択するゲートを常時有効化し、不要な枝刈り計算コストを完全に回避する。

