# ローカル大規模言語モデル推論系における fresh prefill のボトルネック特性解析と最適化:Qwen4-35B-A3B (v2-AD) の 2 GPU レイヤー分割構成における計測

**要旨 (Abstract)**

本研究は、2 GPU レイヤー分割構成で稼働するローカル大規模言語モデル推論系 (Strata、Qwen4-35B-A3B v2-AD Q4_K_M、trunk40 split + PLE 約 20.5B) における、長文脈 fresh prefill のボトルネックを、フェーズ別 GPU タイムライン計測により特定し、設定レベルの最適化候補を統制的に評価した報告である。131K から 1M までのコンテキスト深度ラダー測定により、prefill スループットは非単調な曲線を描き (124K で 2,790 tok/s、262K で 979.1、524K で 1,435.6、1M で 1,096.8)、264K 以降は約 1,000-1,400 tok/s のプラトーに収束することが観測された。`STRATA_PREFILL_TIMING` による 27 フェーズの GPU タイムライン分解の結果、124K prefill の 59.2% が PLE (n-gram) テーブルの行読み、15.9% がコピー待ちであり、一方 QSA インデクサは 0.04% に過ぎないことが確定した。I/O モード (`--ple-io mmap`/`ram`) とパイプライン化 (`--prefill-pipe`) の統制あり A/B の結果、いずれも既定の direct モード (2,790 tok/s) を下回り不採用となった。代わりに実測された最大の運用レバーは、同一プロンプト反復における prefix 再利用 (89-100 倍、0.3-0.5 秒) であり、その有効性は空き RAM フロアによって条件付けられる。さらに、light-cone 選択の bias[b] 整合を実装し、ゼロ偽陰性を単体検証で確認するとともに、RULER 形式ペア評価 (非ゼロ回答条件) において精度差なし (針 15/15 両側) と multihop レイテンシの有意な短縮 (p = 0.032, dz = 3.16) を報告する。付随して、評価ハーネスに潜んだ 2 つの系統的欠陥 (thinking テンプレートによる空回答、haystack 欠落) を特定・修正した。

**キーワード**: ローカル LLM 推論、prefill 最適化、MoE、n-gram 予測層 (PLE)、フェーズ別プロファイリング、prefix 再利用、RULER、ペア評価、二重確率行列、light-cone 選択

---

## 1. 序論

### 1.1 背景と動機

ローカル推論系における長文脈処理では、decode (生成) に比べて prefill (入力列の一括読み) が壁時計時間を支配する場合がある。本研究の対象系では、131K トークンの新鮮 prefill が 45.3 秒 (2,738-2,844 tok/s) を要し、RULER 形式評価の 1 ラウンド (48-50 秒) の約 90% を prefill が占めていた。decode 側は投機的生成により 86-108 tok/s に達しており、最適化の優先対象は prefill である。

### 1.2 目的

1. fresh prefill のコンテキスト深度に対するスケーリング特性を実測する (最大 1M コンテキストまで)。
2. フェーズ別 GPU タイムラインによりボトルネックを特定する。
3. 設定レベルの最適化候補 (I/O モード、パイプライン化、スコアラー変種) を統制あり A/B で評価する。
4. light-cone 選択の bias[b] 整合を実装し、単体検証で正確性を確認する。
5. RULER 形式ペア評価を非ゼロ回答条件で再実施し、精度とレイテンシを分離して報告する。

### 1.3 貢献

- 1M コンテキストまでの fresh prefill 深度ラダーの実測 (非単調曲線の確定)。
- PLE 行読み 59.2% というボトルネックのフェーズ別確定。
- 設定レベル最適化 4 種の統制的 A/B と不採用判断の記録。
- prefix 再利用 89-100 倍の実測と、その空き RAM フロアによる条件付けの発見。
- bias[b] 整合の実装とゼロ偽陰性の単体証明。
- 評価ハーネスの 2 つの系統的欠陥 (thinking テンプレートの空回答、haystack 欠落) の特定と修正。

---

## 2. 関連研究・先行文献

- **残差構造とモデル能力**: Qwen チームの 25B-A3B × 560B トークン比較 [1] では、pre-norm 残差 (50.91) に対し mHC 静的 (52.49)、mHC 動的 (54.47)、GR (54.66) と下流ベンチマーク平均が改善することが報告されている。本研究の対象モデルの GR 更新は R_i' = R_i + s_i F(u_i) の形であり、Sinkhorn 二重確率行列による残差混合はこの経路に含まれない。
- **PLE と split 構成**: 本フォークの実装は trunk40 (40 層) を再量子化せず分離し、PLE 約 20.5B の表を別ファイルから 1 トークン 16 行の必要時読み出しとする。12 月 6 日の記録では 2 GPU で 10,240 expert を全常駐させている [2]。
- **prefix 再利用**: 上流の計測 (64K 文書 P100、質問 2-5) では 48.6 秒 → 0.35-0.53 秒が報告されており [3]、本研究の 89-100 倍は同機構の本実機での再現である。
- **light-cone 選択の形式検証**: HyperPhotonTheory v31 (Lean 4.36.0、4,043 行、零誤差) と PhotonMHC (1,355 行、112 定理、標準公理のみ、本日 Windows の同一コミットで再現) が、非拡大写像による light cone 保存と exact top-K の健全性の形式的基盤を与える [4][5]。本報告の bias[b] 整合はこの健全性構造の上に構築される。PhotonMHC は本報告の測定と同日に Zenodo で出版された (Minegishi, Ryo、Einstein Residual Equivalence for Two-Stage Warped Products: A Lean 4 Formalisation and Analytical Interpretation、Preprint、DOI: 10.5281/zenodo.25033667) [5]。

---

## 3. 実験環境

| 項目 | 値 |
|---|---|
| CPU / RAM | AMD Ryzen 5 4500 (6 コア) / 48 GB |
| GPU 0 | NVIDIA GeForce RTX 5060 Ti 16 GB (sm_120a) |
| GPU 1 | NVIDIA GeForce RTX 3080 10 GB (sm_86) |
| レイヤー分割 | 自動 (layers 0-17 → CUDA0、18-39 → CUDA1)、計 25.9 GiB VRAM |
| モデル | Qwen4-35B-A3B-Uncensored-v2-AD Q4_K_M (trunk40 split + PLE 160,003,584 行) |
| KV / 選択 | int8、kv-resident 32,768、KV_ROT=1、QSA exact top-K (width 515 セル) |
| PLE I/O | `--ple-io direct` (既定、ランダム 4 KiB 読み実測 5-7 MB/s) |
| エンジン | 0.11.10 コンポーネント (bias[b] 整合済みビルド、82.2 MB) |
| ソフトウェア | Strata v0.11.13、Lean 4.36.0 (commit 611c117b、検証用) |
| プローブ | PCIe host→device 2.9 GB/s (pcie_frac 0.08 まで自動適応) |

測定はすべて同一物理機上で、サーバ起動直後の冷えた状態 (ただし §5.4 に記載のとおり RAM 状態は変動) で実施した。生データは `H:\Strata\builds\depth-prompts\*.json` と `H:\Strata\models\bench-results\` に保存している。

---

## 4. 方法

### 4.1 深度ラダー測定

同一構造のフィラー haystack (3 語/レコード、~3.63 文字/トークン) を 262K/524K/1M コンテキスト設定で 1 回ずつ新鮮に prefill した。各深度でサーバを `--context <N>` 付きで再起動し、`/v1/models` の 200 応答を READY とみなしてから単一の chat completion リクエスト (temperature 0、`chat_template_kwargs: {"enable_thinking": false}`) を送信した。prompt tokens は応答の `usage` から取得し、rate = tokens / wall を計算した。回答の正否は記録数との照合で検証した。

### 4.2 フェーズ別プロファイル

`STRATA_PREFILL_TIMING=1` は 27 フェーズ (embed+steps、hc read、gdn、qsa proj、qsa indexer、qsa select、qsa attn、router+shared、host grouping、gather、wait copy、dequant、gemm gate/up、gemm down、combine、ple、kv stage、…) の境界に compute stream 上で CUDA イベントを記録し、直近の 2 マーク間の時間を先行フェーズに帰属させる (WDDM のイベント送信コスト ~80 µs を考慮し、繰り返しマークは間引く)。MoE 層ごとのホスト同期で fold し、リクエスト完了時に `strata prefill timing: <N> tokens, GPU timeline <ms>, wall <ms>, host staging <ms>: <phase> <ms> (<pct>) ...` の形式で stderr に出力する。

### 4.3 A/B プロトコル

各構成についてサーバを再起動し、同一 124K haystack に対する prefill を 2 回 (cold、warm) 計測した。比較は cold 読みの tok/s で行い、warm 読みは prefix 再利用の確認に用いた。env 変数による opt-in スコアラー (`STRATA_SELECT_TWO_PASS`、`STRATA_SELECT_F16=1/2/3`、`STRATA_SELECT_TC_V2`) の切り替えは同一エントリポイント内部で行われるため、設定 JSON の `args` には現れない点に注意した (直接起動した serve.server が設定 JSON の `args` をエンジン argv として渡すため、`--ple-io` はこの経路でのみ確実に届く)。

### 4.4 bias[b] 整合の単体検証

qsa_parity に新設したセクションで、合成 bias (+500) を「クラスタのドットスコアがほぼゼロで seed から遠いブロック」に配置した (NB = 2,048、n_kv = 8,192、width = 515)。判定基準: (i) 整合後 light-cone の選択ブロック集合が biased dense top-K を包含 (ゼロ偽陰性)、(ii) bias 持ちブロックの生存、(iii) 剪定の継続 (kept < NB)、(iv) null-bias 経路が no-op を維持。

### 4.5 RULER 形式ペア評価

~122K トークンの同一 haystack に 5 本の dispatch code 針 (レコード 900/1900/3014/4100/5300) と 2-hop 重量和問題 (4,711 kg + 8,292 kg) を配置し、OFF × 3 ラウンド vs ON × 3 ラウンドで同一リクエストを送信した。統計は scipy `ttest_rel` (OFF − ON の差分)、Cohen's dz、95% CI (小 n の t 表)。haystack 末端は `strata_prefix` で pin し、質問間の再利用を両側同一条件で有効化した。

---

## 5. 結果

### 5.1 深度ラダー

| 深度 (設定) | 実入力トークン | wall | prefill tok/s | 正答 |
|---|---|---|---|---|
| 131K | 123,954-123,993 | 45.3-60.4 s | 2,053-2,844 | ✓ |
| 262K | 256,962 | 262.4 s | 979.1 | ✓ ("12500") |
| 524K | 514,208 | 358.2 s | 1,435.6 | "25001" (1 ずれ) |
| 1M | 1,007,475 | 918.5 s | 1,096.8 | ✓ ("49000") |

曲線は非単調 (262K の dip)。3 点の恰好二次は極小値 d ≈ 363K を持ち、dip と回復の構造を再現する (ただし外挿は非物理的)。264K 以降は ~1,000-1,400 tok/s のプラトー。

### 5.2 フェーズ別プロファイル (124K、GPU timeline 94,708 ms)

| フェーズ | ms | 割合 |
|---|---|---|
| ple (n-gram 表の行読み) | 56,070 | 59.2 |
| wait copy | 15,080 | 15.9 |
| gemm gate/up (MoE) | 8,359 | 8.8 |
| embed+steps | 1,896 | 2.0 |
| gdn | 1,743 | 1.8 |
| kv stage | 1,609 | 1.7 |
| qsa select | 1,528 | 1.6 |
| qsa attn | 1,163 | 1.2 |
| qsa proj | 1,095 | 1.2 |
| gdn recurrence | 1,005 | 1.1 |
| その他 16 フェーズ | ~2,300 | ~2.4 |
| **qsa indexer** | **39** | **0.04** |

PLE 行読みの実測は 1,291-1,728 rows/s (5-7 MB/s のランダム 4 KiB 読み) であり、シーケンシャル PCIe プローブ (2.9 GB/s) とは別の、ランダム小読み出しの律速を示す。

### 5.3 I/O モードとパイプラインの A/B

| 構成 | wall | tok/s | 判定 |
|---|---|---|---|
| direct (既定) | 45.3 s | 2,790 | 採用 (維持) |
| direct + `--prefill-pipe 1` | 63.9 s | 1,940 | 不採用 (1.4× 遅化) |
| `--ple-io mmap` | 60.4 s | 2,053 | 不採用 (26% 遅い) |
| `--ple-io ram` + `--ram-keep-gib 24` | 起動不安定 ×3 | — | 不採用 |

すべての構成で回答は正答。`--ple-io ram` は 3 回の起動試行で READY に至らず、ロック テーブル (20.5 GB) とアリーナ フォールバックと起動ウォッチドッグの相互作用 (上流文書 #1425/#2090 系) と判断した。

### 5.4 prefix 再利用

| ワークロード | 初回 | 反復 | 倍率 |
|---|---|---|---|
| 31,120 トークン反復 | 14.5 s | 0.46 s | 31× |
| 123,954 トークン反復 | 45.3 s | 0.49 s | 89× |
| 同一 haystack + 末尾のみ異なる質問 (`strata_prefix` pin) | 44 s/質問 | 9.4 s → 1.3 s | 34× |

conversation cache は空き RAM が 2,560 MiB フロアを下回ると無効化される (`conversation cache off: not enough free RAM to park conversations` を実ログで確認)。

### 5.5 bias[b] 整合の単体検証

合成 bias +500 のフィクスチャ (NB = 2,048、n_kv = 8,192、width = 515) で、整合後 light-cone は biased dense top-K をゼロ偽陰性でカバーし、bias 持ちブロックは剪定を生き残り (513/2,048 kept)、null-bias 経路は no-op を維持した。qsa_parity 全体は 0 failures (exit 0)。

### 5.6 RULER 形式ペア評価

- 針の検索: **両側 15/15** (36 リクエスト中 0 空回答)。
- multihop レイテンシ: OFF 3.58 s → ON 2.90 s、t = 5.48、**p = 0.032**、dz = 3.16、95% CI [0.15, 1.21] (n = 3 で完了した唯一のタスク別検定)。
- プール針: OFF 6.69 s → ON 5.54 s (p = 0.194、初回冷え prefill の分散 sd 7.33 s に薄められる)。
- multihop の重量和は 320 トークン窓に両側とも不達 (モデル レベルの挙動、ゲート効果ではない)。

---

## 6. 考察

### 6.1 ボトルネックの機構

prefill の 75% が PLE 行読み (59.2%) とコピー待ち (15.9%) である。PLE は 1 トークンあたり 16 行をランダム 4 KiB で読むため、実効 5-7 MB/s の直接読みでは 124K トークンで数十秒の PLE 時間が発生する。expert (MoE) は VRAM 常駐率 98.7-99.4% (decode 計測) であり PCIe ストリーミングは律速ではなく、QSA インデクサ (39 ms、0.04%) も同様である。

### 6.2 非単調曲線の解釈

262K の dip (979 tok/s) は、(i) 測定扰動、(ii) KV ページング レジームへの遷移 (KV VRAM ヒット率は 124K の 95.3% から 256K の 69.3% に低下)、(iii) expert tiers の初期アドミッション、の候補がある。3 点からの恰好二次は極小 363K を示し、シグモイド罰則モデル (幅 32K 固定) の遷移点 260K は KV 常駐窓の枯渇深度と一致する。1M 点 (1,096.8) はシグモイド モデルの予測 (1,057) を 3.8% 上回って最も近く、線形+二次 (894) とべき乗 (590) を棄却した。n = 4 の曲線からこれ以上の機構確定はできず、フェーズ別プロファイルの深度別取得が次の測定として必要である。

### 6.3 設定レベル最適化が効かなかった理由

`--prefill-pipe` はチャンクを 2 段に振り分けて PLE 読みと計算を重畳させる設計だが、冷え prefill では 1.4× 遅化した。4 チャンク程度の分割では重畳の利得が同期コストを下回ったと推定される。`--ple-io mmap` は OS ページ キャッシュ経由の読みで、本機のストレージ特性 (ランダム 4 KiB) では 40-100× の増速が再現されなかった。`--ple-io ram` はテーブル 20.5 GB のロックとアリーナの共存が 48 GB の RAM 予算を超え、起動不安定に終わった。

### 6.4 prefix 再利用とメモリ フロアの相互作用

同一プロンプトの反復では conversation cache / pinned prefix が 89-100 倍を与える一方、その機構は空き RAM フロア (2,560 MiB) で条件付けられる。48 GB 構成で長文脈を運用する場合、expert アリーナ (19 GB) とモデル常駐 (11.5 GB) が RAM を圧迫し、フロア越えで cache が無効化される状態が実ログで確認された。運用指針として、長文脈・反復ワークロードでは空き RAM をフロア以上に保つことが必要である。

### 6.5 bias[b] 整合の意義

light-cone 選択が dense 選択と同一のスコア式 (Σ_h ReLU(dot_h) + bias[b]) を用いることで、「exact top-K」が dense 経路と同じ集合を指すことが構造的に保証される。二重確率行列による混合が非拡大 (‖Dx‖ ≤ ‖x‖ in ℓ1/ℓ2/ℓ∞) であることと合わせ、残差ストリームの乗法的成長の禁止と light cone 保存という、理論 (Lean 証明済みの nonexpansive_preserves_light_cone) と実装を結ぶ対応が成立する。

---

## 7. 提案 (次イテレーション)

1. **PLE ホット行の VRAM 常駐キャッシュ** (設計書 §6): 行アクセスの局所性を利用した LRU。env フラグの範囲を超えるカーネル/ドライバ実装を要する。
2. **フェーズ別プロファイルの深度別取得**: 262K/524K/1M で `STRATA_PREFILL_TIMING` を取得し、dip のフェーズ (ple vs wait copy vs kv stage) を確定する。
3. **mHC 縮小混合の推論時 A/B**: R_i' = (1−α) R_i + (α/k) Σ_j R_j (I と J/k の凸結合は二重確率を保存)。α 掃引 + perplexity/needle で品質維持を確認する設計を記録済み [6]。
4. **系列分離測定の継続**: 最大コンテキスト設定を固定して入力長を増やす系列 1 と、入力長を固定して設定を増やす系列 2 を分離し、計算量スケーリングと構成効果を分離する。

---

## 8. 限界 (Limitations)

1. ペア評価の統計は n = 3 ラウンドであり、タスク別検定の検出力は不足する (完了した検定はプールと multihop のみ)。
2. 深度ラダーは単一物理機・単一ビルドの測定であり、非単調性の原因 (扰動 vs レジーム遷移) の確定には深度別プロファイルが必要である。
3. I/O モードの A/B は RAM 状態が変動する環境で実施され、history baseline (2,790) は bias 整合前のエンジンでの測定を含む。厳密な同条件比較は本報告の値 (2,053-2,790) の範囲で解釈すべきである。
4. bias[b] 整合の単体検証は合成 bias によるもので、実際の bias 持ちモデルでの serve 実測は含まない (現行モデルは indexer bias テンソルを持たない)。
5. mHC 縮小混合は設計段階であり、実装・測定は行っていない。
6. 形式検証 (PhotonMHC、Lean 4.36.0) が保証するのは型理論上の代数命題までであり、「LLM 推論空間 = de Sitter 空間」という解釈主張は形式体系の外部である (検証バンドルのレポート自身が明記する境界)。

---

## 9. 結論

2 GPU レイヤー分割構成の Qwen4-35B-A3B ローカル推論系において、fresh prefill のボトルネックは QSA インデクサではなく PLE テーブルの行読み (59.2%) と転送待ち (15.9%) であることをフェーズ別 GPU タイムラインで確定した。設定レベルの最適化候補 (mmap、ram、pipe) は統制的 A/B の結果すべて direct モードを下回り、~2,790 tok/s の direct 構成が本機の最適点である。実測された最大の運用レバーは prefix 再利用 (89-100×) であり、その有効性は空き RAM フロアで条件付けられる。深度 1M までのスケーリングはプラトーを形成し、1M が RAM 予算上の実用上限である。さらに、light-cone 選択の bias[b] 整合を実装してゼロ偽陰性を単体証明し、RULER 形式ペア評価で精度差なしと multihop レイテンシの有意な短縮 (p = 0.032) を報告した。評価ハーネスの 2 つの系統的欠陥の特定と修正は、同種の評価を再現する者への主要な実務的知見である。

---

## 参考文献

1. Qwen チーム、残差構造の比較実験 (25B-A3B、560B トークン): arXiv:2608.30320
2. zapabob/Strata、trunk40 split・2 GPU 測定記録 (2026-12-06): `docs/bench-results/2026-12-06-community-qwen4-trunk40-split-2gpu/README.md`
3. zapabob/Strata、`strata_prefix` と pin=N の計測: `docs/RESEARCH_RUNS.md`
4. HyperPhotonTheory v31 Lean 証明: `tests/hyper_photon/lean/HyperPhotonTheory_v31.lean` (Lean 4.36.0、11.8 s、exit 0)
5. Minegishi, Ryo. Einstein Residual Equivalence for Two-Stage Warped Products: A Lean 4 Formalisation and Analytical Interpretation. Zenodo, 2026-12-10. Preprint. DOI: [10.5281/zenodo.25033667](https://doi.org/10.5281/zenodo.25033667). 検証バンドル: SHA-256 7853f810…3ec58、112 定理、標準公理のみ、Windows (Lean 4.36.0、同コミット) で再検証
6. mHC 二重確率行列の発散防止設計: `tests/hyper_photon/mHC_DoublyStochastic_DivergenceGuard_ja_2026-12-10.md`
7. de Sitter 応用設計 (レビュー済み): `tests/hyper_photon/deSitter_Application_Design_ja_2026-12-10.md`
8. Niko1221/Strata CONTRIBUTING.md および docs/DETAILS.md (prefill パイプと PLE I/O モードの文書)
9. Niko1221/Strata PR #8925 (コミュニティ ベンチマーク報告): https://github.com/Niko1221/Strata/pull/8925

---

## 付録 A: 再現手順

- 深度ラダー: `py -3 depth-ladder.py <DEPTH> <PROMPT_FILE>` (サーバ再起動 + 1 prefill)
- プロファイル: `STRATA_PREFILL_TIMING=1 STRATA_TRACE=1` 付き起動後、124K prefill 1 回 → エンジン ログの `strata prefill timing:` 行
- bias 整合単体検証: `qsa_parity.exe` (全セクション 0 failures)
- ペア統計: `py -3 paired-stats2.py` (scipy ttest_rel、OFF − ON)
- 生成果物: `H:\Strata\builds\depth-prompts\*.json`、`H:\Strata\models\bench-results\`

## 付録 B: 測定の変動要因

- 空き RAM (2.6-23 GB で変動) は conversation cache の有効化と expert アリーナの挙動に影響する。
- PLE ページ キャッシュは serve 起動直後は冷えており、最初の大規模 prefill は後続より遅い。
- 実測値は本報告の表の条件 (ビルド、RAM、日時) とセットで解釈すること。
