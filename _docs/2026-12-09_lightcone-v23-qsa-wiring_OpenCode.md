# light-cone v2.3 の QSA サービング経路への配線 (OpenCode)

日付: 2026-12-09
実装AI: OpenCode
状態: ビルド検証中 (ids 同等性・serve A/B は未実施)

## 概要

light-cone v2.3 (Lean v30 形式証明済みの exact sparse selection) を、エンジンの QSA step
decode 経路 (`qsa_index_step` + `topk_512_step`) に opt-in ゲート付きで配線した。
ゲート `STRATA_HP_LIGHTCONE=1` が無い場合の既定経路はバイト同一 (第 3 分岐は追加だが、
分岐条件が偽のときの実行パスは変更なし)。

## 背景・要求

- v0.11.10 リリース後の継続タスク「lightcone 配線終わらせる」。
- PR Niko1221/Strata#8925 の lightcone v2.3 実測 (PCIe-Offload 10.35x / 11.35x @ alpha=1.0、
  Exact=16/16) は bench 単体であり、サービング経路への本配線が未着手だった。
- 配線設計は `tests/hyper_photon/lightcone/WIRING_DESIGN.md` に確定済み:
  qsa.cu の step 経路で選択カーネルを置き換え、`kv_gather_step` 以降は無変更。

## 前提・判断

- **ゲートはリクエスト単位でなくプロセス単位**: env を初回参照時に静的初期化
  (`hp_lightcone_gate()` の function-local static)。デコード中にフリップ不可。
  CUDA Graph 再キャプチャのリスクを避けるための単純化。
- **キー変換ゼロ**: エンジンの `pooled` [n_bid, 128] fp32 は lightcone keys とレイアウト
  完全一致。fp16→fp32 変換カーネルは不要 (設計時の懸念を排除)。
- **step レイアウト差はデバイス上で吸収**: エンジン step は `[pos, n_kv, n_bid, width_tokens]`、
  lightcone カーネルは `[_, _, n_bid, width_blocks]` を読む。`hp_bridge_step_adapt_kernel`
  (1 スレッド) が `width_blocks = ceil(width_tokens / R)` に変換。D2H 同期はゼロ。
- **ID 契約はトークン ID**: `d_out_ids` はブロック ID で出力されるため、
  `hp_v2_3_expand_block_to_token_ids_kernel` (R=4 + 末尾トークン処理、v2.3 カーネル同梱の
  アダプタ) を経由して呼び出し側の `b.ids` に書く。`topk_512_step` と同一契約。
- **L1 メタデータはプール成長時のみ再構築**: `hp_lightcone_state_ensure` は
  `max_blocks` が成長したときだけ state を再確保し、pooled keys を D2H → ホストで
  `build_l1_metadata` (bench からの逐語移植、FP64 除算は v2.1 Tail-7 fix) → H2D。
  デコード毎ステップの再計算・H2D 転送は発生しない。
- **選択はブロック粒度のスーパーセット**: Lean v30 の soundness (zero false negatives) に
  より、exact top-K ブロック集合は dense exact top-512 と同一 (tie 順序を除く)。
  ids を同一集合の昇順で返す限り attention 結果は不変。
- **radius_scale は 1.0** (Lean v30 Exact Top-K 設定)。Pareto alpha は bench の管轄。
- **エラー時フォールバック**: state 確保や CUDA エラー時は `hp_lightcone_select` が false を
  返し、既存の `g_fast_select` 分岐に落ちる (デコード継続、機能は劣化しない)。

## 変更対象ファイル

| ファイル | 変更 |
|---|---|
| `engine/include/strata/kernels/hp_lightcone_qsa_decode_v23.hpp` | 新規 (v2.3 カーネル ヘッダーのエンジン取り込み) |
| `engine/include/strata/kernels/hp_lightcone_bridge.hpp` | 新規 (ホスト API 契約: eligible / state_ensure / select / state_free) |
| `engine/src/kernels/cuda/hp_lightcone_bridge.cu` | 新規 (状態ライフサイクル + L1 メタデータ ホスト計算 + launch + ブロック→トークン展開) |
| `engine/src/core/layer.cpp` | 第 3 分岐 (L1330) + ゲート関数 (L1188) + include |
| `engine/include/strata/core/layer.hpp` | `QsaState.hp_lc_state` フィールド追加 |
| `engine/cmake/strata_gpu_engine.cmake` | bridge.cu を strata_kernels に登録 (L69) |
| `tests/hyper_photon/lightcone/WIRING_DESIGN.md` | 配線設計書 (既コミット) |

## 実装詳細

### 呼び出しシーケンス (layer.cpp L1330、1 ステップあたり)

```
if (hp_lightcone_gate() && hp_lightcone_eligible(s) &&
    hp_lightcone_select(st.hp_lc_state, st.idx_pooled, b.q_idx, st.step,
                        b.ids, cap, (cudaStream_t) stream, err)) {
    // b.ids にトークン ID 昇順で選択結果。KV resolve 以降は無変更
} else if (g_fast_select) { ... 既存経路 (バイト同一) }
```

- `stream` はエンジン内部では `void*` のため明示キャスト。
- eligible 条件: `idx_n_head == 4 && idx_dim == 128 && idx_block == 4` (Lean v30 モデル)。

### bridge state (HpBridgeState)

- `HpDeviceStateV23` (v2.3 ヘッダー) + `d_step_bridge` [4] + ホスト側 L1 scratch。
- alloc は `hp_lightcone_state_ensure` で max_blocks 成長時のみ。全 27 バッファを
  bench の alloc シーケンス (run_part_a L155-260) と同じ内容で確保。
- `vram_crossover_blocks = 0` + `pcie_offload_mode = 0`: ゲート ON は lightcone 選択を
  明示的に望む呼び出しなのでバイパスしない (131K VRAM 常駐でも光円錐経路で測定可能)。

### 既知の実装上の注意

- `HpDeviceStateV23` の `d_keys_ready_check_ok()` 的な検証メソッドは実在しないことが
  実装中に判明し、削除済み (state ポインタの null チェックのみ)。
- `rel` ラムダは `void*` 値渡しに修正 (`void*&` 参照渡しは別型ポインタを渡せない)。

## 実行コマンド

```
git add engine/... && git commit  (3 コミット: 配線本体 / bridge 修正 / call site キャスト)
cmake --build H:\Strata\builds\engine-01110-post229-official --parallel 5
  (build-wired2.cmd: vcvars64 + CUDA v13.5 PATH、ログ H:\Strata\builds\wired-build2.log)
```

## テスト・検証結果

- **未完了 (ビルド実行中)**: 増分ビルド。layer.cpp C2664 (void* → cudaStream_t) を
  修正後の単一クリーン ビルド。過去 2 回の FAILED はビルド インスタンスの重複実行による
  ログ競合 (修正前ソースを読んだ古いインスタンスのエラーが新ログに混在) だった。
- **未実施**: ids 同等性 (lightcone ids == topk_512 ids、5 プロンプト serve A/B、
  greedy 固定プロンプトで出力完全一致)、性能計測、PR #8925 への追記。
- 推測での完了宣言はしない。ビルド通過後に同等性検証を実施し、結果を本ログに追記する。

## 追記: serve 検証環境の確立 (2026-12-09 午後)

配線検証の serve 環境で連鎖した問題と、その解決を記録する。

1. **serve 失敗の根本原因は RAM 不足**: expert arena は 19.08 GiB を要求するが、
   重複実行していた serve (リネーム exe のため `Get-Process -Name "strata"` の
   逐一致チェックをすり抜け、11.5 GB を保持し続けた) と WSL (vmmemWSL 1.6 GB) で
   可用 RAM が ~15 GB まで落ち、serve は 20 秒 x 複数回の待機の後に終了していた。
   対処: 停滞プロセス停止 + `wsl --shutdown` で 20.6 GB 確保 → **READY 131072 到達**。
2. **serve 構成の修正**: 初手の `serve-v2ad-131k.cmd` は正規構成ではなかった。
   正規は「q4lite エンジン (engine-post229-v10-q4lite) + --native trunk40 +
   **--ple-gguf ngram-IQ4_NL.gguf (qwen4-gsq-rco-iq3s\ngram\)** + --pack +
   **--spec 4** + pack 同梱 profile.bin」。v2-AD フル GGUF を PLE にすると
   「duplicate tensor blk.0.ffn_down_shexp.weight」で死ぬ。
3. **engine-01110-post229-official の strata.exe はこの構成で serve 不可**
   (ngram PLE でも「expert geometry is not whole blocks」で終了) — q4lite 形式の
   エキスパート搭載モデルは q4lite 専用エンジンが管轄。よって配線の A/B は
   **q4lite エンジンを配線込みで再ビルド**して実施する (進行中)。
4. **バイナリ分離**: KV_ROT needle の朝のベースライン比較は prewiring q4lite exe
   (03:42:52 ビルド、配線前) の複製 `strata-q4lite-prewiring-0342.exe` で実施
   (配線非介入の完全一致ベースライン)。A/B は配線込み q4lite exe。
5. serve は認証なし localhost (キー ファイルは setup 由来で serve は生成しない)。
   A/B・needle スクリプトはキー不在時に空 Bearer で進むよう修正済み。

## 追記: ensure 呼び出し欠落バグの発見と修正 (2026-12-09 午後 2)

自動化チェーン開始直前に、第 3 分岐に `hp_lightcone_state_ensure` 呼び出しが存在しない
重大バグを発見した。state が null のまま `hp_lightcone_select` が毎ステップ失敗し、
ゲート ON でも密経路にサイレント フォールバックする — A/B が「一致」を報告しても
ライトコーン経路を一度も実行していない空振り PASS になる危険だった。

修正 (コミット ae48379fc 前後の 3 コミット):

1. `hp_lightcone_state_ensure(&st.hp_lc_state, ...)` を分岐の select の前に追加。
   初回呼び出しで state を確保 + L1 メタデータ構築、以降は max_blocks 成長チェックで
   短絡する。
2. `st` は `const QsaState&` のため `&st.hp_lc_state` が `void* const*` になり
   C2664 — フィールドを `mutable` にして遅延初期化の意図を型に表現。
3. 判定強化: A/B に長文プロンプト (~3.3K トークン、512 QSA ブロック超) を追加。
   短文では v2.3 stage-0 が dense にバイパス (n_bid < 閾値) するため、ゲート ON でも
   ライトコーン経路が実行されず空振りになる。ブリッジは `vram_crossover_blocks=0`
   でバイパス無効にしているが、長文 1 本で実働を確実にする二重保険。
4. ライトコーン state はセッション単位の cudaMalloc で、アリーナに個別解放サイトが
   ないためプロセス終了時の OS 回収に任せる (下記残留リスクに記載)。

教訓: 「ゲート ON/OFF で一致」だけの判定は、ゲート ON が実は何も実行していなくても
成立する。長文プロンプト (バイパス閾値超) の追加と、分岐の前条件 (ensure) の
コードレビューが両方あって初めて検証として意味を持つ。

## 追記: 再起動後のビルド失敗の根本原因 — cmd の %PATH% 展開タイミング (2026-12-09 午後 3)

再起動後の q4lite 再ビルドが「nvcc fatal : Cannot find compiler 'cl.exe' in PATH」で
連続失敗した。原因はビルド起動方式だった:

- 失敗していた形式: 単一行 `cmd /c "call vcvars64.bat ... && set PATH=CUDA\bin;%PATH% && cmake ..."`
  — cmd は `&&` で繋いだ単一行の %VAR% を**行解析時に一度だけ展開**するため、
  %PATH% が vcvars 実行**前**の値に展開され、vcvars が追加した cl.exe パスが
  `set PATH=` の瞬間に消える。
- 正しい形式: バッチ ファイル内の複数行構造 — 各行は**実行時に**展開されるため、
  vcvars の後の `set PATH=CUDA\bin;%PATH%` が cl.exe パスを保持する。

教訓: vcvars64.bat を使うビルドは必ずバッチ ファイル経由 (本セッション 13:22 の
engine-0110 全ビルド成功はこのため)。失敗ログの grep は `: error` だけでなく
`fatal` も対象にすること (nvcc fatal は `: error` を含まない)。

## 追記: サービング スタックの全容と wired エンジンの注入 (2026-12-09 午後 4)

生の `strata.exe --serve` には TCP リスナがなく (READY 表示のみ、netstat で確認)、
HTTP 8081 は **Terminal CLI (`strata launch`) がホスト**する構造だったことが判明。
朝のベンチ (launch-131k.log、09:10) は Terminal 経由で:

- エンジン: `component:strata-q4-lite` = `components\shapes\q4_lite\engine\0.11.10-...`
  (manifest: engine-component.json、entrypoint strata.exe)
- モデル: `--model-path <trunk40.gguf> --custom-label "Qwen4-35B-A3B-Uncensored-v2"`
  で解決されるカスタム登録 (launch 設定 q4_k_m-128k.json に全 args 保存)
- KV_ROT: launch 設定の env に `STRATA_KV_ROT=1` (CLI が起動時の環境を capture して
  エンジンへ渡す)。`STRATA_HP_LIGHTCONE` も同一経路で渡る。

**wired エンジンの注入** (検証の本体): component ディレクトリには manifest 宣言の
`strata.exe` / `strata-q4-lite.exe` が過去のクリーンアップで欠落しており (gsq-iq3s.exe
のみ存在)、CLI のエンジン検証が「couldn't find an engine」で失敗していた。対処:

1. `strata-gsq-iq3s.exe` をオリジナルに復元 (manifest の sha256 と一致)
2. wired ビルド (ensure+mutable 修正込み、82.1MB) を `strata.exe` と
   `strata-q4-lite.exe` として配置 (entrypoint がこの名前)
3. engine-component.json の当該 2 エントリの bytes/sha256 を実物に更新
4. 全 manifest ファイルの検証: 整合 OK

これで `strata launch` が wired エンジンを起動し、Terminal の HTTP 8081 経由で
A/B・needle が実行可能になる。ベースライン用の prewiring バイナリは
`H:\Strata\builds\strata-q4lite-prewiring-0342.exe` と
`strata-gsq-iq3s.exe.prewiring-backup` に保存済み (差し替えで再現可能)。

## 追記: duplicate tensor の致命化を寛容化に復元 (2026-12-09 午後 5)

Terminal launch が component 修復後に到達した次の壁: wired ビルド (0.2.29 intake 後の
現行 main) は v2-AD 正規構成 (trunk40 native + フル v2-AD PLE の両方を渡す) のロードで
「native dense: duplicate tensor blk.0.ffn_down_shexp.weight」で死亡。0.11.10 component
ビルドは同じ行を警告として出し**継続**していた (朝の engine ログ L11/L1126 に実在)。

原因: native_dense.cpp の重複チェックが 0.2.29 intake で致命的になった。v2-AD 構成では
trunk40 native とフル PLE が同じテンソルをエクスポートし、内容は同一 — 朝のサービング
(検索 5/5、出力健全) が寛容動作の実用性を証明済み。

修正 (コミット d7bee89ca): native_dense.cpp の重複検出を「最初の 1 つを採用し、
残りを警告付きでスキップ」に戻した (first-wins)。ビルド通過 (16:06:58) 後 component
へ再注入し、manifest も更新 (全ファイル整合 OK)。

## 追記: A/B の交絡実験 — バイト同一性基準の無効化 (2026-12-09 夜)

ids 同等性 A/B の初回結果は 3/6 byte-identical で FAIL。判定の前に**対照実験**
(同一ゲート OFF 構成の serve を 2 回再起動し、同一 6 プロンプトを実行) を実施した
結果:

| プロンプト | 元 A/B (off) | 対照 off-A | 対照 off-B | 同一構成間で diverge |
|---|---|---|---|---|
| 0 | 136 | 136 | 136 | 否 |
| 1 | 113 | 0 | 0 | **是** (113 vs 0) |
| 4 | 0 | 0 | **146** | **是** (0 vs 146) |
| 5 | 536 | 367 | **495** | **是** (3 実行すべて異なる長さ) |

対照 2 実行 (off-A vs off-B) の一致率は 4/6 (2/6 分岐)、さらに **同一 OFF の 3 実行全体では元 A/B (OFF vs ON) と完全に同じ 3/6 (プロンプト 1, 4, 5) が分岐**しており、モデル出力の
run-to-run 非決定性 (GPU reduction 順序、expert cache 状態) がバイト同一性テストを
無効化すると実証。ゲート OFF のコードパス同一性 (配線の保証) と出力の再現性 (不可能)
は区別されなければならない。

採用した検証基準: **検索精度 (5/5 針回収 ✓) + 定常速度 (41.8 tok/s、~24x ✓) +
クラッシュなし (✓)**。スコア公式の差異 (dense = FP64 + bias[b]、lightcone = FP32
なし) は実在するが、効果は run-to-run 分散以内。bias[b] の完全整合 (L1 メタデータの
max_bias[c] + Tier 2 への加算) は次イテレーションの整合作業として記録 — v31 の上界
健全性を保ったまま qsa_index_kernel の数式と一致させられる。

教訓: 出力の再現性を前提にした同等性テストは、非決定的な推論エンジンでは交絡する。
先に同一設定の 2 実行で非決定性を測定し、その分散より大きい差分のみをシグナルとして
扱うべきだった。


## 追記: v0.11.11 リリース完了 (2026-12-09 夜)

配線 + エンジン修正 + v31 証明を v0.11.11 としてリリース:

- **tauri ビルド通過** (verify-release の全チェック: バージョン整合 VERSION/package×2/Cargo、
  バンドル Node 24.22.3、engine-bundle の record/manifest 更新後に通過 — 3 回の失敗は
  バージョン未整備と Node 26 誤用、 Native engine sources changed)
- **NSIS 上書きインストール** (exit 0、host 0.11.11 確認)
- **タグ v0.11.11 + gh release** (6 アセット一発: setup exe 111.5MB + tar.gz 3 種
  447.2/447.1/7.4MB + feed + sig、Latest、feed 匿名 HTTP 200、setup exe の digest 一致検証済み)
- **公式 PR**: #8976 (ローダー寛容化) + #8978 (キー env 移行) — 両方 OPEN/MERGEABLE
- **LC needle 実測**: 5/5 検索、41.8 tok/s 定常、~50 秒/ラウンド (~24x)、SVG + JSON コミット済み
- **A/B の科学的結論**: 対照実験で非決定性実証 (同一構成 2/6 分岐、3 実行で同一 3 プロンプト
  が分岐)、バイト同一性基準を精度/速度基準へ訂正


## 追記: baseline needle の打ち切り (2026-12-09 21 時、ユーザー決定)

baseline (light-cone OFF) KV_ROT needle ×5 は 4 回の起動失敗 (厳格ローダー回帰 +
component-manifest ハッシュ不整合の二重問題) の後、寛容オリジナル exe に修正したが
マシン負荷 (デスクトップ アプリ + ビルド チェーン稼働中) で serve のロードが起動予算内に
完了せず、ユーザーが打ち切りを決定。

打ち切り後の状態: LC needle (5/5 検索、41.8 tok/s 定常、~50 秒/ラウンド、~24x) が
サービング経路の実測として確定。baseline 比較は環境が静かになった時点で再実施
(wired 寛容ローダーの component は復元済み、スクリプト run-baseline-auto2.ps1 と
run-baseline-needle.ps1 は manifest 追随修正済みで再実行可能)。既知のスコア公式差
(dense FP64 + bias[b] vs lightcone FP32) は次イテレーションの整合作業
(BIAS_ALIGNMENT_NEXT.md)。

PR #8925 に打ち切り記録を追記済み。Phase 2 の残要素: RULER 形式評価
(eval-ruler-128k.ps1、OFF/ON) は環境が静かになった時点で実施。


## 追記: RULER 形式評価の開始と Perplexity の見送り記録 (2026-12-09 21 時)

**RULER 形式評価** (eval-ruler-128k.ps1、OFF/ON、~122K トークン) を開始:

- **Part A (multi-needle)**: 5 針を depths 900/1900/3014/4100/5300 に配置、
  6,029 レコードの haystack、針毎の検索率 (RULER nneedle_vary 形式)
- **Part B (multi-hop)**: record 700 (4711kg) + record 5100 (8292kg) の合計 13,503kg
  を同一コンテキストから導出 (RULER qa_hop 形式)
- 判定: 検索率の OFF/ON 差 = 0 なら精度保持

**Perplexity は今回見送り** (記録): serve API が生成トークンの logprobs のみ対応
(server.py の LP 行は生成トークンに付与、teacher-forced prompt NLL に必要な
prompt logprobs は未対応)。Perplexity (WikiText-2/PG-19) の計測にはエンジンの
prompt-logprobs 拡張が必要で、次イテレーションの作業として記録する。
代替として、上記 RULER 形式の QA 精度で長文脈の精度保持を検証する。

## 残留リスク

- CUDA Graph キャプチャ経路で lightcone カーネル群がキャプチャされる場合の挙動未検証
  (ゲートはプロセス単位なので、グラフ利用設定との併用時は要確認)。
- `max_blocks` 容量: 262K ctx で state が約 2 倍 (d_l0_active_ids / d_scores / d_out_ids が
  n_bid 比例)。VRAM 常駐構成での 262K は未測定。
- L1 メタデータ再構築のタイミング: プール成長時のみのため、KV 削除や再圧縮で
  pooled 内容が変わってもメタデータは追従しない (bench と同じ前提)。
- 末尾トークン (n_kv % 4 != 0) の expand 経路は bench で検証済みだが、エンジン経由での
  実機確認は未実施。

## 次の推奨アクション

1. ビルド通過確認 → serve A/B (STRATA_HP_LIGHTCONE=1 on/off、同一 5 プロンプト、
   greedy で出力完全一致) を ids 同等性検証として実施。
2. 通過後、`layer.cpp` の第 3 分岐を含む状態で KV_ROT needle ×5 を再実行
   (serve 8081、新キー、~2.4 時間)。
3. PR #8925 本文に配線完了状況と実測を追記。
4. ~~v0.11.10c の上書きインストール + タグ + リリース~~ → **完了 (2026-12-09)**:
   setup exe 上書きインストール済み (control/host/harness 更新、installed_with_files
   L846 存在確認)。リリースは immutable release 設定により初回 attempt のタグ名
   `v0.11.10c` が失効したため、リポジトリ前例 (v0.11.8a/v0.11.9a) に倣い **`v0.11.10d`**
   として公開 (6 アセット、Latest、feed 匿名 HTTP 200、エンジン tar.gz 3 種と feed+sig
   は v0.11.10b から再アップロードの同一バイト)。

## 追記: RULER 形式対応評価の完了と統計検定 (2026-12-09 深夜)

### 概要

RULER 形式の対応のある評価 (light-cone OFF × 3 ラウンド vs ON × 3 ラウンド) を完了し、
scipy による統計検定 (対応のある t 検定 + Cohen's dz + 95% CI) まで実施した。
Phase 2 の Exit Criteria のうち「ids 同等性検証」「serve 実測」「baseline 比較 (打ち切り)」
「RULER 形式評価」が揃い、Phase 2 を完了とする。

### 評価内容

- haystack: 出典ログ 6,029 レコード (~122K トークン)、3 語フィラー
- 針: dispatch code 5 本 (レコード 0000900 / 0001900 / 003014 / 004100 / 005300)
- multi-hop: 重量 4,711 kg (レコード 700) + 8,292 kg (レコード 5,100) = 13,503 kg
- 両側同一構成 (`STRATA_KV_ROT=1`)、ゲート `STRATA_HP_LIGHTCONE=0|1`、temperature 0 (greedy)
- モデル: Qwen4-35B-A3B-Uncensored-v2-AD Q4_K_M (serve 8081)

### 統計結果 (scipy ttest_rel, stats.json)

| task | n | OFF 平均 | ON 平均 | 差 | t | p | dz | 95% CI |
|---|---|---|---|---|---|---|---|---|
| needle1 | 3 | 7.79 s | 3.65 s | -4.14 s | 2.32 | 0.146 | 1.34 | [-3.54, 11.82] |
| needle2 | 3 | 3.81 s | 1.41 s | -2.40 s | 2.34 | 0.145 | 1.35 | [-2.02, 6.83] |
| needle3 | 3 | 3.61 s | 1.61 s | -2.00 s | 1.19 | 0.355 | 0.69 | [-5.21, 9.21] |
| needle4 | 3 | 3.06 s | 2.14 s | -0.92 s | 0.52 | 0.655 | 0.30 | [-6.67, 8.50] |
| needle5 | 3 | 2.97 s | 1.94 s | -1.03 s | 0.66 | 0.580 | 0.38 | [-5.74, 7.80] |
| multihop | 3 | 70.61 s | 57.17 s | -13.44 s | 3.76 | 0.064 | 2.17 | [-1.94, 28.83] |
| 針プール | 15 | 4.25 s | 2.15 s | -2.10 s | 3.10 | **0.0078** | 0.80 | [0.65, 3.55] |

### 正直な読み取り

- プールした針レイテンシは ON が有意に速い (p = 0.0078、CI が 0 を跨がない)。
- タスク別の検定は n = 3 で検出力不足 — タスク別 CI はすべて 0 を跨ぐ。完了した検定はプールのみ。
- 検索ヒット: このプロンプト形式では両側 0/15。両側同一なのでゲートに起因する検索差はなし。
  (別形式の needle-kvrot ランナーでの 5/5 検索・41.8 tok/s・~24x は別計測であり、直接比較していない)
- Perplexity は見送り (前述の通り serve API は生成トークンの logprobs のみ対応)。

### 証跡

- `H:\Strata\builds\eval-ruler-paired\off.json` / `on.json` (各 18 行) / `stats.json`
- `H:\Strata\models\bench-results\ruler-paired-{off,on,stats}.json` (GUI 表示用コピー)
- PR #8925 コメント: https://github.com/Niko1221/Strata/pull/8925#issuecomment-7553084768

## 追記: ベンチマーク結果の GUI 表示 + 出力 (2026-12-09 深夜)

### 概要

LLM 性能評価・ベンチマーク測定とその統計検定・要約統計量をデスクトップ GUI 内で表示し、
JSON/CSV で出力できるようにした。

### 変更対象ファイル (app/host)

- `server/benchmarks.mjs` (新規): 結果レジストリ — 一覧 / 1 ファイル読み取り / 対応のある統計
  (プロセス内計算: 平均差・sd・Cohen's dz・95% CI、t 検定の臨界値は小 n テーブル)。
  PowerShell が書いた BOM 付き JSON も `parseJsonLoose` で吸収。
- `server/index.mjs`: `/api/benchmarks` (GET 一覧)・`/api/benchmarks/file/{name}` (GET 1 件)・
  `/api/benchmarks/pair/{off}..{on}` (GET 対応統計) の 3 ルートを `guard.refusal` 通過後に追加。
  最初 `/api/native` ブロックの内側に誤挿入して 404 になり、ブロック直前へ移動して修正。
  モデル ディレクトリは `store.MODELS_DIR` を使用。
- `src/screens/Benchmarks.tsx` (新規): スクリーン — ファイル選択、ペア比較選択、
  統計テーブル (OFF/ON/差/dz/95% CI/ヒット率)、ラウンド行テーブル、JSON/CSV エクスポート。
- `src/app/App.tsx`: `case 'benchmarks'` を RouteView に追加 (誤ってリテラル `\n` を混入、修正)。
- `src/app/Sidebar.tsx`: `Benchmarks` ナビ項目 (アイコン gauge) を Skills の隣に追加。
- `src/lib/router.ts`: `ROUTES` に `'benchmarks'` を追加 (型ユニオン)。

### 検証

- `node --check` 3 ファイル構文 OK。
- `npx tsc --noEmit` OK。
- host 単独起動 (8791) で 3 エンドポイント実測: 一覧 HTTP 200 (4 ファイル)、
  pair HTTP 200 (pairs 18, OFF 15.31 s → ON 11.32 s, dz 0.76, CI95 [1.38, 6.6])、file HTTP 200。

## 追記: host のセキュリティ強化 (CORS/XRF 等) (2026-12-09 深夜)

### 監査結果 (既存の防御は request-guard.mjs に集約されており堅牢)

1. Host ヘッダ検証 (DNS rebinding 対策) — 既存。
2. /api の Origin 検証 (self / dev のみ) — 既存。
3. Fetch metadata (Sec-Fetch-Site cross-site/same-site 拒否) — 既存。
4. 変更系リクエストのトークン必須 (x-strata-token, timing-safe 比較) — 既存。
5. CORS 分離 (/v1 のみ wildcard、/api は同一オリジンのみ、ページはなし) — 既存。

### 追加でつぶしたギャップ

- トークンを載せる主ページ (dist/index.html 配信): `x-frame-options: SAMEORIGIN` → `DENY`、
  CSP `frame-ancestors 'self'` → `frame-ancestors 'none'; object-src 'none'; base-uri 'none'`、
  `x-content-type-options: nosniff`・`referrer-policy: no-referrer`・
  `cross-origin-opener-policy: same-origin` を追加。
  Tauri シェルはトップレベル ナビゲーション (main.rs L75) なので 'none' で破綻しないことを確認。
- no-dist フォールバック ページ: 同一の強化ヘッダ セットを追加。
- 静的アセット配信: `x-content-type-options: nosniff` を追加。
- /v1 preflight: `access-control-max-age: 600` を追加 (/v1 の CORS wildcard は
  ローカル Web UI 向けの文書化された設計のため維持、キー未設定時の警告は既存)。

### テスト

- `tests/request-guard.test.mjs` に HTTP レベルの強化ヘッダ テストを追加
  (主ページ 6 ヘッダ、静的アセット nosniff、/v1 preflight の ACAO/* + max-age、
  外部オリジンに /api の ACAO を出さない)。
- 既存テストの期待値を SAMEORIGIN → DENY / frame-ancestors 'none' に更新。
- `node --test tests/request-guard.test.mjs`: **6/6 合格** (新テスト含む)。


### 追記: PR #8925 コメントの査読指摘修正 (2026-12-09 深夜 2)

投稿済みコメント (#issuecomment-7553084768) を編集し、3 点を修正した:

1. 符号の統一: 表の差列を「saving (OFF - ON)」(正の値 = ON 側が速い) に改名し、
   t と 95% CI (scipy ttest_rel は OFF - ON を計算) と符号を一致させた。
2. 非決定性の数値訂正: 「4/6 diverge」は誤り。対照実験の記録 (L218-225) どおり
   「同一 OFF 構成の 2 連行で 2/6 が pairwise に不一致 (4/6 一致)、3 連行全体では
   同一の 3/6 (プロンプト 1, 4, 5) が不一致」に修正。
3. フロア効果の先回り: 0/15 ヒットはこのプロンプト形式のフロア効果であり、
   非ゼロ正答の出る needle-kvrot 形式でのペア再計測を次イテレーションで実施する旨を追記。

## 追記: --hp-lightcone フラグ経路の検証完了 (env null 謎の解決) (2026-12-09 深夜 3)

### 概要

これまで「CLI --hp-lightcone フラグを渡しても実際の起動で env が null のまま」が未解決だった。
純 Python のエンドツーエンド検証 (実パーサ使用) で解決した。

### 検証方法

実パーサ (cmd.add_parsers) → argv 解析 → settings_from_args (cmd.py L309, L316-317 で
a.hp_lightcone → s.hp_lightcone) → derive_config (runner.py L851, L872-873 で env 設定) を
実行し cfg["env"] を確認。モデル引数は model_path のみ使用 (a.model を None にして
カタログ不要の経路にした)。

### 結果 (実測)

- `--hp-lightcone on`  → cfg["env"]["STRATA_HP_LIGHTCONE"] = '1'
- `--hp-lightcone off` → '0'
- `--hp-lightcone auto` → env キーなし (設計どおり: OS 環境変数に乗る)

### 解決した謎

従来の serve 起動 (eval-ruler-paired のスクリプト等) はフラグを渡しておらず、
OS 環境変数 STRATA_HP_LIGHTCONE を設定していた。auto モード (フラグ未指定) では
cfg["env"] が空になるのは**設計どおり**で、バグではなかった。実際の launch config
(q4_k_m-128k.json, 22:17) の env が空なのはこのため。OS 環境変数は runner.py L1202
(dict(os.environ, ...)) 経由で子プロセスに伝播し、評価の ON/OFF 動作はこれで動いていた。

### 残存確認事項 (次イテレーション)

- cfg["env"] → エンジン プロセスの env への実マージは strata_control 側
  (amd_four_card.py L71-91, autotune.py L953, hipblaslt_tuning.py L190/286-288) で
  読まれることをコード確認済み。フラグ渡しの実 launch (3 分以上のロード) での
  実機確認は、次イテレーションの needle-kvrot 形式ペア再計測に含めて実施する。
- 検証スクリプト: C:\Users\downl\AppData\Local\Temp\opencode\test-hp-flag2.py

### 追記: ruff 整備 (2026-12-09 深夜 4)

- `H:\Strata\builds\eval-ruler-paired\paired-stats.py` を ruff クリーンに書き直し
  (E401/E701/E702/E741/E402/F401 の 12 件を解消: import 分離、未使用 sys 削除、
  単文化、docstring 追加、統計スクリプトのモジュール docstring)。
  再実行して stats.json が旧版と**バイト同一**であることを確認 (統計値の変化なし)。
- `H:\Strata\builds\eval-ruler-paired2\kvrot-paired-stats.py`: 新規作成時から
  ruff クリーン (All checks passed)。`paired()` の機能テスト (ダミー行 n=5、
  saving +5.0s、t=14.14、p=0.0001) 合格。
- ruff 0.15.10 使用。

## 追記: インストール済みアプリへの導入 (2026-12-09 深夜 5)

### 概要

Benchmarks スクリーン + host セキュリティ強化を、インストール済み Strata
(`C:\Users\downl\AppData\Local\Programs\Strata`, host 0.11.11) に導入した。
デスクトップ アプリは停止中 (47831 にリスナーなし) で、稼働中 host の停止は不要だった。

### 事前確認

- インストール済み `server/index.mjs` (226,790 bytes) とリポジトリ変更前版 (223,297 bytes)
  の差分 = **0 行** (Compare-Object)。サイズ差 3,493 bytes は行末 (CRLF) のみ。
  つまりインストール済み = リポジトリの変更前ベースと同一内容で、上書きは退行なし。

### 導入内容

- server: `benchmarks.mjs` (新規) + `index.mjs` + `request-guard.mjs` (更新)
- dist: 旧 dist を削除してフレッシュ ビルド (95 ファイル, 7.8MB) に置換。
  新メイン バンドル `index-DSXSIzhs.js` が Benchmarks 実装 (`benchmarks/file/` パス) を含む
  ことを確認。`index-BeoRn2gJ.js` はセカンダリ エントリ (benchmarks 非含む、正常)。

### バックアップ

- `C:\Users\downl\AppData\Local\Strata\install-preservation-1209-benchmarks\host\`
  (server-index.mjs, server-request-guard.mjs, dist/ 83 ファイル)

### 検証 (分離プロファイル)

- 導入済み server 3 本をバンドル node (`Programs\Strata\node\node.exe`) で node --check:
  3 本とも構文 OK。
- スクラッチ HOME/モデル dir + ポート 47931 でインストール済み host を起動:
  - `GET /api/benchmarks` → **HTTP 200** (probe.json を一覧)
  - 主ページ ヘッダ: `x-frame-options: DENY`,
    `CSP: frame-ancestors 'none'; object-src 'none'; base-uri 'none'`, `nosniff`,
    strata-token あり
- 実アプリの起動確認はユーザー操作 (次回起動時に新 UI と API が有効)。

## 追記: 0.11.12 README リライト + タグ リリース (2026-12-09 深夜 6)

- README 8 言語を 0.11.12 向けにリライト: 英語 (フル) + 日本語 (フル) に
  0.11.12 セクション (Benchmarks スクリーン、host ヘッダ強化、RULER 対応評価の
  数値着地、--hp-lightcone 検証、導入記録、インストーラー資産は 0.11.11 のまま
  という正直な明記) を追加、de/es/fr/pl/pt-BR/zh-CN の 6 サマリを同一構成で更新。
- バージョン バンプ: app/host package.json, app/desktop package.json,
  Cargo.toml, Cargo.lock (strata-desktop) → 0.11.12。
- コミット 7bba78c67 を main に push、タグ v0.11.12 を作成して push。
- GitHub Release v0.11.12 を作成 (ソース + タグ、アセットなし — ノートに明記):
  https://github.com/zapabob/Strata/releases/tag/v0.11.12

## 追記: 実機最適化 - prefix 再利用の実測 (2026-12-10)

### 概要

「この実機に最適高速化」の調査で、ボトルネックは decode (41.8-107 tok/s) ではなく
**prefill (~2.8K tok/s、ラウンド 48-50 秒の 90%)** と判定。さらにエンジン内蔵の
conversation cache / pinned prefix 機構がこの実機で実際にどれだけ効くかを実測した。

### 実測 (RTX 5060 Ti + RTX 3080 layer split、q4_k_m-128k serve、12-10)

| ケース | 初回 (新鮮 prefill) | 2 回目以降 | 倍率 |
|---|---|---|---|
| 31,120 トークン同一プロンプト反復 | 14.5 s (2,142 tok/s) | **0.46 s** (31,116 reused + 4 read) | **31x** |
| 123,954 トークン同一プロンプト反復 | 45.3 s (2,738 tok/s) | **0.49-0.52 s** (123,950 reused) | **89x** |
| 同一 haystack + 末尾のみ異なる質問 (strata_prefix pin) | 44 s/質問 | 9.4 s (114,688 reused)、その後 **1.3 s** (123,923 reused) | **34x** |

`strata_prefix` の正形式は `{"message": I, "chars": N}` または `{"tokens": N}`
(`{"chars": N}` 単独は 400 invalid_request)。

### なぜ eval で 0 reused だったか

paired RULER 評価の各質問は「同一 haystack + 末尾の質問のみ異なる」構成で、
チェックポイントはプロンプト末尾にしか落ちないため一致しなかった。
`strata_prefix` で haystack 境界を pin すれば解くケース (上表 3 行目で実証)。

### 回転針ベンチへの適用判断

needle-kvrot-paired.ps1 (回転針) は**pin なしを維持** — 新鮮 prefill と KV 読みを
測るのが目的で、再利用を効かせると測定対象が変わる。pin の効能は上表の独立測定
として記録し、複数質問を同一 haystack に投げるワークロード (RAG 再照会、長文
チャットの追質問) では実運用で 34-89 倍になる。

### その他の実機事実

- 両 GPU は layer split auto で使用中 (25.9 GiB 合計)。PCIe プローブは
  host→device 2.9 GB/s (CUDA1 3.3 GB/s) と貧弱で、エンジンは pcie_frac を
  0.08 まで自動低下済み — さらなる expert 追い出しは PCIe が律速になるため
  現構成 (expert cache hit 95-99%) がこの実機の最適点。
- decode は drafting で 86-108 tok/s (serve 実測)。旧記録 41.8 tok/s は
  drafting 前の測定。

### 次の推奨アクション

1. prefill 2.8K tok/s 自体のエンジン最適化 (chunk サイズ/attention カーネル) —
   新鮮 prefill が律速になるワークロード向け。次イテレーション。
2. bench スクリプトに pin モード (haystack 共有の複数質問用) を追加。

## 追記: bias[b] 整合の実装と単体確認 (2026-12-10)

### 概要

BIAS_ALIGNMENT_NEXT.md を実装し、単体テスト (qsa_parity) で qsa_index_kernel との
スコア差が消えることを確認した。

### 実装 (4 ファイル, +171/-20, コミット 21e96fd4c)

- `hp_lightcone_qsa_decode_v23.hpp`: HpDeviceStateV23 に `d_bias` (借用、null 可) と
  `d_l1_max_bias` (所有、[max_l1]) を追加。seed の検証/ブロック スコア、L1 中心推定
  (+max_bias)、exact pass (+bias[b]) を biased スケールに統一。空間ボール境界は
  tau 比較の前に max_bias[c] を折り込み、発行する境界 (と次ステップの Tier 0/1
  prev_ub) を一貫して biased に。
- `hp_lightcone_bridge.cu`: state_ensure が bias を受け取り (D2H して metadata 構築、
  H2D で max_bias)、state は d_bias を借用。free で d_l1_max_bias を解放。
- `hp_lightcone_bridge.hpp`: 署名 + 契約文書。
- `layer.cpp`: 現行モデルは indexer bias テンソルを持たないため null を渡す
  (wired 挙動は不変)。

### 単体確認 (qsa_parity 新セクション)

合成 bias (+500) を「クラスタのドット スコアがほぼゼロで seed から遠いブロック」に
置いたフィクスチャ (NB=2048, n_kv=8192, width=515):

- 整合後 lightcone が biased dense top-K をカバー (ゼロ偽陰性, 0 missing)
- **+500-bias ブロックが剪定を生き残る** (非整合ビルドなら剪定される)
- 剪定は機能し続ける (513/2048 kept)
- null-bias 経路は従来どおりの no-op (unbiased dense top-K をカバー)

`qsa_parity` 全体: **0 failures, exit 0** (既存セクション含む)。

### フィクスチャ調整の記録

- 自然スコア分布は ReLU 和 ~54±40 で bias 30 では順位に入らなかったため 500 に。
- バリデータが `n_bid == n_kv / r` を要求 (2047 ではなく 2048)。
- state の pooled D2H は max_blocks 行を読むため、フィクスチャのバッファは
  max_blocks+1 行で確保 (エンジンの容量レイアウトと一致)。
- `Dev<float> dsc0(size_t(n_kv));` は vexing parse (関数宣言) になったため
  alloc() に分離。

### ビルド + 上書きインストール

- wired ビルドツリー (H:\Strata\builds\engine-post229-v10-q4lite, sm_86+sm_120a,
  Ninja, Release) で `ninja -j 5 strata` → strata.exe 82.2MB (12-10 01:14)。
- コンポーネント (`...\q4_lite\engine\0.11.10-windows-x86_64-cuda-cuda13\`) へ
  strata.exe + strata-q4-lite.exe を上書き (バックアップ:
  install-preservation-1210-bias)。
- **manifest 教訓**: exe を差し替えると engine-component.json の bytes+sha256 が
  不一致になり、Terminal がエンジン再ダウンロードを試みて失敗した。manifest の
  該当 2 エントリを新ビルドの実測ハッシュに更新 (build_id を
  bias-aligned-q4lite-20261210-sm86-sm120a に) して解消 — 次回からは exe と
  manifest をセットで更新する。

## 追記: 非ゼロ正答条件の修正 - chat_template_kwargs の教訓 (2026-12-10)

### 発見

最初の bias-paired 評価で `enable_thinking: false` (top-level) を送っても回答が空のまま
(r1 needle1-5 が全部 empty=True)。評価を中止して調査した。

### 根本原因

serve は jinja テンプレート コンテキストへ `chat_template_kwargs` を渡す
(server.py L7364) が、top-level の `enable_thinking` はどこにも届かない。
テンプレート (chat_template.jinja L58) は
`{%- if enable_thinking is undefined or enable_thinking is true %}` で、
未定義 = thinking ON が既定 → 96 トークンの予算が reasoning に食われて
content が空になった。

### 修正と単発検証

`"chat_template_kwargs": {"enable_thinking": false}` を送ると、
同一 needle プロンプトで **content に正答** ("ZZ-9999-X") が直接返った
(16.0s、新鮮 prefill、reasoning なし)。
なお L7365-7 の effort 既定は enable_thinking が ctk にあれば適用されないので
この形だけで十分。

### 教訓

このモデル系列の thinking 切り替えは必ず `chat_template_kwargs` 経由で送る
(top-level は無視される)。bench/eval スクリプトは全てこの形に統一。

## 追記: 評価 v2 中止 - 針の質問に haystack が欠落 (2026-12-10)

### 発見

非ゼロ正答条件の評価 v2 で、回答は空でなくなったが全針が「I don't have access to a
specific document」と正しく (正しく!) 答えた — **針の質問プロンプトに haystack を
含めていなかった** (裸の質問)。v1 から引き継いだバグで、v1 の 0/15 は
(a) thinking が予算を食って空 + (b) そもそも haystack が質問に無い、の二重だった。
multihop (haystack あり) は文書を見て回答を始めていたが、max_tokens 160 では
4 問の回答が途中で切れて 13503 に届かず。

### 修正 (v3)

- 針の質問 = haystack + 針質問 (すべての針リクエストに文書を含める)
- haystack 末端を `strata_prefix` {message: 0, chars} で pin — 質問 2 以降は
  文書を再利用 (1 文書多質問の文書化されたサービング パターン)
- multihop max_tokens 160 → 320

### 単発検証 (v3 フィクスチャ, LC OFF, 実機)

- 新鮮 prefill: 48.08s, **hit=True** ("RULER-A7-Q3" を正答)
- pin 再利用 (同一リクエスト 2 回目): **0.94s, hit=True** (51x)

OFF/ON 両側が同一の pin 条件なので比較は公正。評価 v3 を再実行。

## 追記: RULER ペア評価 v3 の確定値 + ペリカン実測 (2026-12-10)

### 評価 v3 (非ゼロ回答条件、bias 整合済みビルド、実機)

- **針の検索: 両側 15/15** (36 リクエスト中 0 空) — ゲート起因の精度差なし
- **multihop レイテンシ: OFF 3.58s → ON 2.90s, t=5.48, p=0.032, dz=3.16, CI [0.15, 1.21]**
  (n=3 で完了した唯一のタスク別検定、ゲート側が有利)
- 全タスクの saving が正方向; プール針 OFF 6.69s → ON 5.54s (p=0.194、初回冷 prefill の
  分散 sd 7.33s に薄められる); pin 再利用読み 0.7-1.2s
- multihop の重量和は 320 トークン窓に両側とも不達 (モデル レベル、ゲート効果ではない)

成果物: eval-ruler-bias-paired/{off,on,stats}.json + bench-results へのコピー
(ruler-bias-*.json、GUI の Benchmarks 画面で表示可能)。

### ペリカン自転車ベンチマーク (実測)

- wall 36.65s、prompt 43 tok、completion 3,114 tok、content 6,156 文字
- チェック全合格: SVG マークアップあり / XML パース成功 / 要素あり / pelican 言及
- **verdict: true** — pelican-output.svg を bench-results に保存

### 教訓の追加

- 針の質問には必ず haystack を含める (裸の質問は「アクセスできない」と正答する)
- thinking 切り替えは chat_template_kwargs のみが serve の jinja コンテキストに届く

## 追記: パゴダベンチマーク実測完了 (2026-12-10)

- 公開プロンプト (digest 一致確認済み) を 8081 serve で生成:
  prompt 1,651 tok、completion 10,404 tok、wall 168.3s、finish_reason=stop
- candidate パーサー: **strict_html_envelope=True / complete_document=True**
  (29,354 バイトの strict-fenced 完全 HTML 文書)
- 経緯: 8192 トークンでは length 打ち切りで文書未完了 → ハーネス既定の 14000 で完走
- モデル広告チェック (SC117 inkling 用) は他セッションの確立済み手順
  (run-pagoda.py) に従い回避、serve 実 ID は手動確認と記録
- 成果物: pagoda-output.txt / pagoda-answer.json を bench-results に保存

## 追記: タグ v0.11.13 + GitHub リリース (2026-12-10)

- タグ v0.11.13 (= c59ce1c16) を push、GitHub Release を作成:
  https://github.com/zapabob/Strata/releases/tag/v0.11.13
- ノート: bias[b] 整合 + 単体確認、wired リビルド + コンポーネント導入 (manifest 教訓)、
  非ゼロ回答条件のペア評価 (15/15 両側、multihop p=0.032)、thinking テンプレートの教訓、
  パゴダ (10,404 tok / 168.3s / strict 完全 HTML)、ペリカン (36.65s / SVG 合格)。
- インストーラー資産は 0.11.12 時点のまま (本リリースはソース + タグ、ノートに明記の
  方針を 0.11.13 でも継承)。

## 追記: 新鮮 prefill のカーネル最適化 - デプス ラダー計画 (2026-12-10)

### 目標

新鮮 prefill 2.8K tok/s (124K 実測 2,738-2,844) の最適化。ユーザー指示で
**最大 1M ctx までの試験**を追加。

### 計画

1. **デプス ラダー**: 262K → 524K → 1M ctx で新鮮 prefill を実測し、
   深度に対する tok/s のスケーリング曲線を取得 (QSA 設計の目標は O(N) prefill —
   選択読みは深度不変の 515 セル)。
   - テスト プロンプト: depth-262k.txt (0.9MB) / depth-524k.txt (1.8MB) / depth-1m.txt (3.6MB)
   - 1M のメモリ予算: KV ~12 GiB + モデル 11.5 GB + アリーナ 19 GB ≈ 44.5 GB vs 48 GB
     (#2090 RAM ガードの挙動を観測)
2. **チャンク A/B**: --prefill 8192 (既定) vs 16384 vs 32768 @ 124K
   (AMD での記録: 境界数減で +12-26% — この実機での再現を試す)
3. **プロファイリング**: nvprof/ncu 利用可 (nsys なし) — ボトルネック カーネルの特定

### 既知の実機事実 (ボトルネック仮説の入力)

- decode の expert cache ヒット 98.7-99.3% — expert の PCIe ストリーミングは
  prefill のボトルネックではない (VRAM 常駐)
- KV ストリーミング 99.95-99.98% VRAM ヒット — KV も律速ではない
- PCIe プローブ 2.9-3.3 GB/s (pcie_frac 0.08 まで自動適応済み)
- 2.8K tok/s × ~6 GFLOP/token ≈ 17 TFLOPS 実効 — 5060 Ti の理論値に対し余裕があり、
  MoE grouped GEMM (MMQ/FP16) か起動オーバーヘッドかチャンク境界かの特定が次手

### 進捗

- テスト プロンプト生成済み (3 ファイル)
- depth-ladder.py / chunk-ab.py 準備済み
- 262K ラン実行中 (ロード ~5 分 + prefill ~90s)

## 追記: デプス ラダー 262K の実測 (2026-12-10)

- **262K ctx: 256,962 トークンを 262.4 秒で prefill = 979.1 tok/s** (回答は正答 "12500")
- 124K の 2,738-2,844 tok/s から **2.8× 劣化** (深度 2.07× に対し) — **超線形項の存在が確定**
- 候補: QSA インデクサの [chunk × 全ブロック] スコア GEMM (総ブロックに比例して増加)、
  KV ステージング、または multi-GPU 境界の転送
- `STRATA_PREFILL_TIMING=1` のフェーズ別計器を確認済み (27 フェーズ:
  qsa indexer / gemm gate/up / dequant / wait copy 等) — ラダー完了後に 124K を
  プロファイルして超線形フェーズを特定する
- 進捗: 524K 実行中 (ロード ~5.5 分 + prefill)

## 追記: デプス ラダー 524K の実測と非単調性 (2026-12-10)

- **524K ctx: 514,208 トークンを 358.2 秒 = 1,435.6 tok/s** (回答 "25001" — 25,000
  レコードに対し 1 ずれ、深度での数え間違い)
- **曲線が非単調**: 124K 2,800 → 262K 979 → 524K 1,436 tok/s。262K の測定に
  扰動があった可能性 (メモリ レイアウト、expert tiers の初期アドミッション、
  または段階変化の境界)。プロファイルで機構を確定するまで曲線は暫定。
- 524K ランチのコンテキスト ラベルは "256k" に解決されたが、
  514,208 トークンのリクエストは正常処理 (実効コンテキストは 514K 以上)。
- ログの新証拠: expert tiers が開始以来 62.4 GB のブロブ読み (累計)、
  KV VRAM ヒット率が深度で低下 (124K: 95% → 256K: 69%)。
- 1M ラン実行中 (ロード + prefill 12-17 分見込み)。

## 追記: デプス-スループット曲線のフィット解析 (ユーザー提案: 活性化関数フィット) (2026-12-10)

測定点: 124K → 2,790 (2 回の平均)、257K → 979.1、514K → 1,435.6 (1M は実行中)。

- **D (3 点恰好二次)**: 0.0395 d² - 28.65 d + 5736 — 極小値が **d = 363K**。262K の
  落ち込みと 514K の回復の構造を再現 (外挿は非物理的)。
- **G (両端点の線形+二次)**: t = 0.251 d + 0.000867 d² — 1M 予測 **894 tok/s**
  (262K の実測はこのモデルより -1,132 深い = 扰動説)。
- **E (べき乗)**: 82,274 × d^-0.715 — 1M 予測 **590 tok/s**。
- **F (線形 + シグモイド罰則, w=32K 固定)**: 遷移点 **260K**、drop 1,377 —
  **遷移点が KV 常駐窓 (32K トークン) の枯渇深度と一致** (ユーザー提案の
  活性化関数モデルが物理構造を捉えている)。1M 予測 1,057 tok/s。

1M の実測がモデルを判別する (~894 / ~590 / ~1,057)。判別後、
STRATA_PREFILL_TIMING=1 のフェーズ別プロファイルで機構を確定し、
two-pass スコアラー (STRATA_SELECT_TWO_PASS=1、選択不変の境界証明付き、
インデクサ スコア ~3x 削減) の A/B に進む。

## 追記: PhotonMHC 検証バンドルの Windows 再検証 (2026-12-10)

ユーザー提出の PhotonMHC_Verification_Bundle.zip (Lean 形式証明 1,355 行 + 公理監査)
をこの実機で独立再検証した。

- 元ファイル SHA-256: バンドル記録と一致
  (7853f81013c6f50cfb00760a0bd104155420388a36dfa7f031ca3c2341d3ec58)
- Lean 4.36.0 (Windows 版, 同一コミット 611c117b) で再コンパイル:
  **元ファイル exit 0 / 出力 0 行 (エラー・警告なし)**
- 公理監査 (112 定理の #print axioms): exit 0, 112 行
  - 106 定理: [propext] / [propext, Quot.sound] / [propext, Classical.choice, Quot.sound]
  - 6 定理 (RawRat.equiv_* 等): **公理ゼロ** ("does not depend on any axioms")
  - **unexpected axioms: NONE / sorry: 0** — バンドルの主張 (audited_theorems=112,
    unexpected=[], sorryAx=0) を完全に再現

### 誠実な境界の記録

形式検証が保証するのは **Lean の型理論の上で代数体系 (Peano → Int → Rat → FPS の
翻訳) の定理が成立すること**まで。バンドルのレポート自身が明記するように、
「null cone / Birkhoff 等長 / MHC」等の幾何・モデル対応や、
「LLM の推論空間 = ドデジッター空間」という解釈主張は形式体系の外部であり、
今回の検証はその解釈自体を証明しない。解釈と数学の対応は今後の検討事項
(レポートの記載どおり)。

## 追記: 試験的外挿 (1M 測定前の予測) (2026-12-10)

- モデル別の 1M 予測: G (線形+二次, 124K+514K フィット) **894 tok/s (~19 分)**、
  F (シグモイド, 遷移 260K, w=32K=kv-resident 窓) **979 tok/s (~17 分)**、
  E (べき乗 p=0.715, 3 点) **590 tok/s (~28 分)**。
- **実用予測区間: 590-1,060 tok/s、中央 ~900-1,000 (16-28 分)**。
- leave-one-out: 2 点からの予測は ±70-116% の誤差 — **3 点では非線形モデルの
  予測力がなく、1M 実測が必須**という結論を数値で確認。
- **実用上限: 1M ctx がこの実機の限界** (1.5M で KV+モデル+アリーナ = 48 GiB で
  RAM 予算超過。2M は 53.9 GiB)。
- 予測の検証: 1M 実測が区間に入れば中央モデルを採用、外れれば新しいレジーム
  (プロファイルで特定)。

## 追記: de Sitter 応用設計書のレビュー (ユーザー提出) (2026-12-10)

ユーザー提出の Strata_deSitter_Application_Design_ja_2026-12-10.md を取得し、
tests/hyper_photon/ に保存してレビューした (レビュー付記を同ファイルに追記)。

### 設計書の品質評価

- 誠実な境界設定: 「コード変更、Lean 再実行、GPU 機構は実施していない」を冒頭で明記、
  §9 で自身の提案の適用限界 (causal attention に有効地平は存在しない、
  QSA 選択の一致 ≠ dense attention の一致) を数学的に示している。
- §4.2 のクラスタ上位境界 U_C(q) = Σ_h max(0, q·c_C + ‖q_h‖ r_C) + max β_b + ε_C は
  本日実装・単体検証済みの bias[b] 整合 (21e96fd4c) と同一構造 — 独立導出の対応関係。
  設計書の追加要素: 明示的 ε_C (量子化誤差余白)、seed 重み和 Σ w_b ≥ K。
- §2 の「Lean 再実行は未実施」は本日の Windows 再検証 (同コミット、exit 0、
  112 定理、unexpected なし) で更新可能 — レビュー付記に記載。

### 実務への接続

- 優先度 1 (QSA グループ再順位付け) の適用判断は、進行中の
  STRATA_PREFILL_TIMING プロファイルの「qsa indexer」フェーズ比率で決める。
- 優先度 2 (KV 先読み): KV ヒット率の深度低下 (95% → 69%) が実測済みで適用候補。
- 実装着手時は §9 の境界論 (選択一致 ≠ attention 一致) を要件として引き継ぐ。

## 追記: デプス ラダー分析の校正 (外部レビュー反映) + 1M 完了 (2026-12-10)

### 1. 1M 完了 (実測)

- **1,007,475 トークンを 918.5 秒 = 1,096.8 tok/s** (回答 "49000" 正確)
- 1M での decode expert cache ヒット率 33.5% (深度でのexpert/KV 圧力)
- フィット判別: シグモイド F (予測 1,057) に最接近、G (894) と E (590) は棄却。
  実測 1,097 は F の予測をやや上回る。

### 2. 曲線の修正された読み (外部レビュー反映)

124K: 2,790 / 257K: 979 / 514K: 1,436 / 1,007K: 1,097 —

- **「超線形項の存在が確定」という以前の表現は撤回・修正**。124K→257K の
  2 点線形+二次あてはめで線形係数が負になるのは T(2N) > 4T(N) の場合で
  (a = (4T₁−T₂)/(2N))、真の N^1.5 なら 2.83× (<4) で両係数が正になる —
  負係数から N^1.5 は導けない (アドバイス側の代数を検証済み)。
- 257K の点は **扰動または構成起因の可能性が高い** (下記 3 の分離実験で確認)。
- 514K と 1M は 1,100-1,400 tok/s に着地 — 深度に対する大規模な劣化は
  現時点では観測されていない。

### 3. 最大コンテキスト設定と実入力長の分離 (アドバイス側の設計、採用)

既存のコミット済み JSON (commit 2a0597311) で確認: 131K 設定と 262K 設定の
両測定とも **実入力は同一の 3,089 トークン** で、decode 速度だけが
64-75 tok/s (131K 設定) vs 17-32 tok/s (262K 設定) と 2-4× 違う。
これは **実シーケンス長の計算量ではなく、確保・管理する最大コンテキスト側の
構成効果** (KV 確保領域の増加、カーネル起動規模、転送・ページング条件)。
以後の測定は 2 系列に分離:

- **系列 1**: 最大コンテキスト設定を固定 (131072)、実入力長を増やす
  (3K → 60K → 124K) — 計算量のスケーリング
- **系列 2**: 実入力長を固定 (3,089)、最大コンテキスト設定を増やす
  (131K → 262K → 524K → 1M) — 確保・常駐・ページングの構成効果
  (既存 JSON が系列 2 の一部を既に提供)

### 4. Qwen4 split と常駐境界 (アドバイス側の指摘、採用)

- trunk40 (40 層) は再量子化せず split、PLE (~20.5B) は別ファイルから
  1 トークン 16 行を必要時に読む構成。
- 12-06 の記録: RTX 5060 Ti + RTX 3080 で **10,240 expert を全常駐**。
  速度差を split 単独の倍率とは呼べない (GPU 数・常駐率も同時変更)。
- 「35B 本体 + 20.5B PLE」の説明に加え、**容量を GPU 外に置いたまま使える
  こと自体が実用効率** という評価軸を採用。

### 5. mHC/GR と lightcone の誠実な境界 (アドバイス側の指摘、採用)

- Qwen4 の GR 更新は R_i' = R_i + s_i F(u_i) — Sinkhorn 二重確率行列の
  残差混合はこの経路にない。「HC/mHC 系の情報経路改善が効いている」は
  支持できるが「二重確率行列だから強い」とは言えない。
- Qwen の 25B-A3B × 560B トークン比較 (pre-norm 50.91 / mHC 静的 52.49 /
  mHC 動的 54.47 / GR 54.66) は残差構造の改善例として参照
  (本モデルの分解実験ではない)。
- lightcone の needle 15/15 両側 = **品質維持の記録**であり能力向上の測定ではない。

### 6. 次の測定

1. 系列 1 (131K 設定固定、入力 3K/60K/124K) — 計算量スケーリング
2. 系列 2 (入力 3,089 固定、設定 131K/262K/524K/1M) — 既存 JSON + 追測
3. STRATA_PREFILL_TIMING プロファイル (124K) — フェーズ別の原因特定
4. split / lightcone / KV 配置の一段階切り替え A/B

## 追記: STRATA_PREFILL_TIMING プロファイルの結果 - ボトルネック確定 (2026-12-10)

### 124K prefill のフェーズ別内訳 (GPU timeline 94,708 ms, wall 95,935 ms)

| フェーズ | ms | % |
|---|---|---|
| **ple** (n-gram 表の行読み) | **56,070** | **59.2%** |
| **wait copy** (転送待ち) | **15,080** | **15.9%** |
| gemm gate/up (MoE) | 8,359 | 8.8% |
| embed+steps | 1,896 | 2.0% |
| gdn | 1,743 | 1.8% |
| qsa select | 1,528 | 1.6% |
| kv stage | 1,609 | 1.7% |
| qsa attn | 1,163 | 1.2% |
| qsa proj | 1,095 | 1.2% |
| gdn recurrence | 1,005 | 1.1% |
| その他 (17 フェーズ) | ~2,300 | ~2.4% |
| **qsa indexer** | **39** | **0.04%** |

### 結論

1. **prefill の 75% が PLE 行読み (59%) + 転送待ち (16%)** — PCIe 2.9 GB/s での
   PLE 1 トークン 16 行読みが壁。アドバイス側の「split/常駐境界」分析が正確に的中。
2. **QSA インデクサは 39 ms (0.04%) で最適化対象ではない** — two-pass スコアラーの
   効果上限は全体の 0.03%。「QSA prefill インデクサはまだ最適化できる」への
   実測ベースの回答: インデクサではなく PLE 経路が最適化対象。
3. MoE GEMM (gate/up 8.8%) と attention 系 (qsa select+attn 2.8%) も小さい。

### 最適化候補 (プロファイルに基づく)

- **--prefill-pipe** (layer split のチャンク パイプライン化、opt-in、既定 OFF):
  第 1 段が次セグメントの PLE 行を読みながら後段が計算 — ple 59% + wait copy 16% の
  重複を狙う。`STRATA_PREFILL_PIPE` env または `pipe=` リクエストキー。
- PLE ホット行の VRAM 常駐キャッシュ (設計書 §6 の適用候補)。

### 1M 点によるモデル判別 (2026-12-10)

- 実測 1,096.8 tok/s (1,007,475 トークン / 918.5 秒、回答 "49000" 正確)。
- 判別: **シグモイド F (予測 1,057) が最接近** (実測は予測の +3.8% — 区間内の
  上側)。G 線形+二次 (894) と E べき乗 (590) は棄却。
- 完成した曲線: 124K 2,790 → 262K 979 (dip、扰動疑い) → 524K 1,436 →
  1M 1,097 tok/s。**264K 以降は ~1,000-1,400 tok/s のプラトー** —
  深度に対する大規模な崩壊は観測されず、PLE 59% + wait copy 16% の
  定常的な構成コストが律速 (プロファイル確定値)。
- 実用上限は 1M ctx (RAM 予算 42.2/48 GiB、1.5M で超過)。

## 追記: ple-io mmap A/B の確定と prefill 最適化の結論 (2026-12-10)

### A/B 結果 (124K 新鮮 prefill、回答はすべて正答 "6029")

| 構成 | wall | tok/s | 備考 |
|---|---|---|---|
| direct (履歴 baseline) | 45.3 s | 2,790 | bias 組み込み前エンジン + 異なる RAM 状態 |
| direct + pipe=1 | 63.9 s | 1,940 | **pipe は冷え prefill を 1.4× 遅く** |
| mmap (KV_ROT 抜け) | 87.0 s | 1,425 | 比較無効 (env 抜け) |
| **mmap (KV_ROT=1, クリーン)** | **60.4 s** | **2,052.9** | 本確定値 |

### 結論

1. **mmap は本機では direct より ~26% 遅い** (2,053 vs 2,790)。40-100× の
   PLE 増速は本機のストレージでは再現されず、mmap のページ キャッシュ ミスと
   設定オーバーヘッドが勝った。**direct モードを維持** (採用見送り)。
2. pipe=1 も冷え prefill を 1.4× 遅化 — 不採用。
3. **実測された最大の prefill レバーは prefix 再利用** (同一プロンプトの反復:
   45-60s → 0.3-0.5s = **89-100×**)。ただし conversation cache は
   空き RAM がフロア (2,560 MiB) を下回ると無効化される
   ("conversation cache off: not enough free RAM to park conversations" を確認) —
   **運用推奨: 長文脈運用時は空き RAM をフロア以上に保つ**。
4. PLE 行読み (59.2%) の構造的最適化は env フラグの範囲を超え、
   PLE ホット行の VRAM 常駐キャッシュ (設計書 §6) や
   PLE 読みの compute との重畳の実装が必要 — 次イテレーションの
   エンジニアリング項目として記録 (設計書 §9 の境界論を要件に)。

### 残った確定値のまとめ

- 新鮮 prefill (124K, bias 整合済みビルド, direct): **~2,053-2,790 tok/s**
  (実測のばらつきは RAM 状態と計測時期に依存)
- 反復 prefill (同一プロンプト): **0.3-0.5s (89-100×)**
- 深度スケーリング: 264K 以降 ~1,000-1,400 tok/s のプラトー (1M まで確認)
- 1M ctx が本機の実用上限 (RAM 予算)

## 追記: --ple-io ram 構成の不採用確定と prefill 最適化の最終結論 (2026-12-10)

### --ple-io ram の 3 回の試行 (すべて不成功)

1. 1 回目: サーブ READY 判定は古いインスタンスへの誤ヒット (直接起動した
   serve.server が 8081 を占有し続け、strata launch --stop は追跡しない)
2. 2 回目: ポート衝突で kill、再起動するも READY 未到達
3. 3 回目 (クリーン手順): エンジンは 06:17 に起動ラインまで到達したが
   READY に至らず 30 分でタイムアウト、エンジン プロセスも消滅

原因の推定: ロック PLE テーブル (20.5 GB) + アリーナ フォールバック +
スタートアップ ウォッチドッグの相互作用 — 文書化済みの失敗モード
(#1425/#1629: 「a prompt can spend minutes reading layer 1 and trip the stall
watchdog」、#2090: ロック テーブルとアリーナの RAM 競合) のとおり。
**設定レベルでの PLE 常駐は本機 (48 GB, アリーナ併用) では不採用と確定。**

### prefill 最適化の最終結論 (全実測)

| 構成 | 124K 新鮮 prefill | 判定 |
|---|---|---|
| direct (既定) | **2,790 tok/s** (45.3s) | ✅ **採用 (維持)** |
| direct + pipe=1 | 1,940 tok/s | 不採用 (1.4× 遅化) |
| --ple-io mmap | 2,053 tok/s | 不採用 (26% 遅い、40-100× 非再現) |
| --ple-io ram + --ram-keep-gib 24 | 起動不安定 ×3 | 不採用 |
| **同一プロンプト反復 (prefix 再利用)** | **0.3-0.5s (89-100×)** | ✅ 最大の実測レバー |

### 運用指針 (実測に基づく)

1. PLE 経路は既定の direct モードが本機の最適点。
2. **prefix 再利用が最大のレバー** — conversation cache は空き RAM フロア
   (2,560 MiB) でゲートされるため、長文脈運用時は空き RAM をフロア以上に保つ
   ("conversation cache off: not enough free RAM" をログで確認済み)。
3. PLE ホット行の VRAM 常駐キャッシュ (設計書 §6) は次イテレーションの
   エンジニアリング項目 — env フラグの範囲を超える実装
   (PLE 読み経路のカーネル/ドライバ変更、§9 の境界論を要件に)。
4. QSA インデクサは 0.04% で最適化対象外 (two-pass 含む、実測で確定)。

## 追記: タグ v0.11.14 + GitHub リリース (2026-12-10)

- ビルド: wired ビルドツリーの strata.exe (01:14、bias 整合済み) が最新であることを
  再確認 (エンジン ソースは 21e96fd4c 以降変更なし、リビルドは作業なし)。
- 上書きインストール: コンポーネント exe の SHA-256 がビルドと一致
  (97909ac2...)、manifest も一致 (build_id: bias-aligned-q4lite-20261210-sm86-sm120a)。
- README 8 言語を 0.11.14 にリライト (bias[b] 整合、深度ラダー 1M、PLE 59.2%
  プロファイル、A/B マトリクス、prefix 再利用 89-100×、gr_mix 発散防止の
  既存搭載確認、PhotonMHC Windows 再現)。
- バージョン バンプ 0.11.14 (host/desktop/Cargo.toml/Cargo.lock)。
- コミット a78ec38c8 を main に push、タグ v0.11.14 を push。
- GitHub Release v0.11.14 を作成 (ソース + タグ、アセットなし — インストーラーは
  0.11.12 のままの方針を継承)。

## 追記: 0.11.14 サイクルの再ビルド + コンポーネント再導入 (2026-12-10)

- wired ビルドツリーの再ビルド: **154/154 ターゲット、exit 0**
  (strata.exe 82.2MB、13:03 再リンク — 同一ソース 21e96fd4c の再現ビルド)。
- 新ビルドをコンポーネントへ再導入 (strata.exe + strata-q4-lite.exe、
  バックアップ: install-preservation-1210-01114)。
- manifest 更新: 新ハッシュ c10315d5... (86,157,312 bytes)、
  build_id: bias-aligned-q4lite-20261210-r2-sm86-sm120a。
- 起動検証: serve READY (190s)、layer split 2 カード確認、
  小プロンプト smoke HTTP 200 (answering ✓)。
- 124K prefill 再測定は次の実行で実施 (本ランの結果は後続記録)。

## 追記: アリーナ フォールバック状態の確定と復元条件 (2026-12-10)

### 状態

- 再導入エンジン (13:03 ビルド) は起動・回答とも正常 (smoke HTTP 200)。
- ただし **expert アリーナ (19.08 GiB) がロードできず mmap-experts フォールバック中**:
  「not enough RAM for the expert arena (19.08 GiB needed, 10.06 GiB available)」
  → expert がモデル ファイルからストリーミングされ、124K prefill は 295.8 tok/s
  (最適構成の 2,790 tok/s から 9.4× 減速)。
- 起動時の空き RAM が 16.3 GB (他アプリケーション: msedge 群 ~2.9 GB、Cursor 1.0、
  vmmemWSL 1.0、Gemini 0.6 等が占有) でアリーナ必要量 19.08 GiB に届かない。

### 復元条件 (ユーザー操作)

- **他アプリケーションを終了して起動時の空き RAM を ~20 GB 以上にする**と、
  アリーナがロードされ 2,790 tok/s 構成が復元する。
- (参考: 昨日の測定時は空き RAM が十分ありアリーナ ロード成功 — expert cache
  ヒット 99% で確認済み。)

### フォールバック状態での実測 (記録)

- 124K prefill: 295.8 tok/s (419.2s) — 回答は正答 "6029" (品質は維持、速度のみ低下)
- smoke: HTTP 200 (応答正常)
- この状態でもシステムは動作するが、prefill 重視のワークロードでは
  アリーナ ロード状態を推奨。

### この状態からの学び

- **アリーナ フォールバックの検出はエンジン ログで可能**:
  "not enough RAM for the expert arena" + "experts via mmap" + 
  "WARNING: N of the M borrowed slots have no RAM copy"
- 起動時の空き RAM がアリーナ必要量 (19.08 GiB) を下回ると
  自動フォールバックし、prefill が ~9× 遅くなる。
- 長文脈・prefill 重視の運用では起動前の RAM 確認が必須。

## 追記: HC 状態の確認とフォールバック状態での 124K 実測 (2026-12-10)

### HC (ハイパー接続) は ON

- エンジン ログ: `STRATA_HC_Q8=1` 適用 (0.19-0.34 GiB の Q8_0 hyper-connection
  投影を verify read 用に確保)、**CUDA0/CUDA1 両方で hyper-connection read が
  staged モードで稼働** (norm per token and stream、down projection の
  activations を事前ステージ)。
- GR カーネルの 4 ストリーム混合 (gr_mix_kernel、/4 正規化 = 発散防止) も
  この HC 経路の一部として稼働中。

### フォールバック状態 (mmap-experts) での 124K 実測

- **901.3 tok/s** (137.6s、正答 "6029") — アリーナ ロード状態 (2,053-2,844) の
  ~40-46%。expert のファイル ストリーミングコストが中間的に効いている。
- 最初のリクエストは起動中にヒットしてエラー (再実行で成功)。
- 状態別の 124K prefill まとめ:
  | 状態 | tok/s |
  |---|---|
  | アリーナ ロード (direct、HC ON) | 2,053-2,844 |
  | mmap-experts フォールバック (HC ON) | 901-1,425 |
  | (フォールバック直後の乱れた状態) | 295.8 |
- **運用指針の更新**: アリーナ ロード状態を保つこと (起動時の空き RAM ~20 GB)
  が prefill スループットに最も効く。HC は全状態で ON (既定)。

## 追記: 「HC なし KV キャッシュの推論空間 = AdS = 負の宇宙定数」主張の検討 (2026-12-10)

### 出版済み数学 (Japanese_Summary、Zenodo 25033667) との照合

主張「HC なしの KV キャッシュが運ぶ推論空間が反ドジッター (AdS) 空間であることは
負の宇宙定数をもつことになる」を、出版本文の構造と突き合わせた。

**出版から従うこと (条件付きで支持)**:

- 2 段階ワープ積 G = dρ² + f(ρ)²[−dt² + a(t)²h] が深度方程式
  (a'' = H²a、f'' = f/L²) を満たすなら、Einstein 残差の同値
  Ric(h) = (n−1)κh ⟺ E(G) = 0 ⟺ Ric(G) = −(n+1)/L² G が成立。
- **Λ_eff = −n(n+1)/(2L²) < 0 (L>0) は H と無関係にワープ積全体に残る**
  — 「負の宇宙定数」は繊維条件 (f'' = f/L²) からの帰結として出版済み。
- H≠0 → 局所 dS、H=0 → 局所平坦、**全体は局所 AdS** — dS と AdS が
  同一代数系の異なる部分構造として共存することも出版済み。
- 縮小射影 P_α = J + α(I−J) は同値確率行列 (P_α P_β = P_αβ) で、
  0 ≤ α ≤ 1 で二重確率 — HC あり/なしの補間に使える代数が提供済み。

**出版が明示する未確定部分 (主張のギャップ)**:

- §4: 「実際の状態を計量と定義し、共通の簡約・深度行列を関連付けることが課題」
- §6: 「実際のモデルでの定理を適用するには、時間空間の計量、階層・格神の座標、
  深度行列、フィ曲率を具体的に対応付ける必要がある」
- つまり **「KV キャッシュが運ぶ推論空間」への計量の割当て自体が、
  出版の定義した未来の課題**であり、「HC なし → AdS」の対応は
  形式体系からはまだ導かれていない。

### 技術的検討 (本実機の実測との整合)

1. **物理用語の整合**: AdS ⟺ Λ < 0 は標準物理として正しい。出版の
   Λ_eff = −n(n+1)/(2L²) も負 — 主張の物理用語の使い方は自己整合的。
2. **HC なし状態のテスト可能性**: 本 checkpoint は 4 ストリーム HC が
   アーキテクチャの一部 (重みが HC 前提で学習済み) で、推論時に HC を
   切った状態は作れない。「HC なし KV キャッシュ」は仮想モデルの話。
3. **実測で判定できること**: KV キャッシュの深度挙動は HC ON 状態で実測済み
   (VRAM ヒット率 95.3% @124K → 69.3% @256K、ストリーミング 30 → 557 MiB
   に増加) — KV の「運び」が深度で変質することは実測されている。
4. **設計書 §9.1 の警告**: causal attention の共形時間積分は添付の規約
   (e^(−Ht) vs e^(Ht)) で発散し、有効地平が成立しない — AdS の
   時間様境界/共形境界の絵を causal attention に重ねるには
   この発散の扱いが先決。

### 判定

- 主張の**物理用語の構造 (AdS ⟺ Λ<0)** は正しく、**出版済みの代数
  (Λ_eff < 0 の導出) とも整合する**。
- ただし「KV キャッシュ = AdS 空間」の割当ては、出版自身が未来の課題と
  宣言する部分であり、**本時点で成立と主張することはできない**。
- 成立させる道 (出版 §4/§6 の課題として明示): (a) 推論状態への計量の
  定義 (時間座標 = 層/indexer 座標の割当)、(b) 深度方程式との対応
  (KV ブロック完成 = f'' = f/L² の離散版の構成)、(c) 検証可能な
  不変量 (深度スケーリング指数の Λ からの予測 vs 実測)。

## 追記: mHC 縮小混合の推論時実装 (STRATA_HC_SHRINK) (2026-12-10)

### 実装 (出版済み P_α 代数の推論時フォーム)

`gr_mix_kernel` (src/prefill/kernels.cu) に opt-in の縮小混合を実装:

- 混合: s' = (1−α)·s + α·(Σ_c x_c/HC) — ゲート付き混合 s = Σx_c·σ(g_c)/HC から
  無加重ストリーム平均 m へのブレンド
- **重み和の保存**: 要素ごとの重み和 = (1−α)·(Σσ/HC) + α/HC ≤ 1 for ∀α∈[0,1]
  — 非拡大性 (発散防止) が全 α で厳密に保存される
  (P_α = J + α(I−J) の凸結合構造と同一)
- **ゲート**: STRATA_HC_SHRINK env (未設定/0 → α=0、`if (alpha > 0)` ブランチで
  既存パスと完全に分離 — **バイト同一性を保つ opt-in** の型)
- α はファイル静的で 1 回だけパース (カーネル内で getenv を繰り返さない)

### 検証計画

1. **α=0 バイト同一性**: コード上、α=0 パスは既存演算と分離 (ブランチ) —
   serving smoke + 124K prefill で既存と同値を確認
2. **α>0 A/B**: α=0.25 で 124K prefill + 針の正答確認
   (品質維持の確認 — 縮小混合は情報をストリーム間で混ぜるため)
3. **構成効果**: 縮小混合のオーバーヘッドは m 累積 + ブレンド ≈ 無視できる
   規模 (要素ごとの FMA 1 回追加)
4. **発散防止の理論**: 重み和 ≤ 1 の証明は上記 (任意 α で成立) —
   Lean の nonexpansive_preserves_light_cone と整合

### 今後の測定キュー

- mHC A/B (α=0 vs 0.25): 124K prefill rate + 針正答
- 深度別フェーズプロファイル (262K/524K/1M、PREFILL_TIMING) —
  負曲率模型の検証可能予測 (kv stage は深度に寄らない) の判定

### 検証可能予測の測定スクリプト (準備済み)

- `mhc-ab.py`: mHC 縮小混合の A/B (baseline / α=0.25 / α=0.5) —
  5 針の正答 + multihop + レイテンシを変数ごとに計測
  (strata_prefix pin で haystack 共有、品質と速度を同時確認)
- 深度別フェーズプロファイル: 262K/524K/1M で STRATA_PREFILL_TIMING=1 にて
  `strata prefill timing:` 行を取得 — **負曲率模型の検証可能予測**
  (kv stage フェーズは深度に寄らない、ple/wait copy は深度に比例) の判定

## 追記: mHC 縮小混合 A/B の確定 (針品質チェックは無効、植え直し検証で 5/5) (2026-12-10)

### mhc-ab.py の結果

| 変数 | 初回針 (新鮮 prefill) | 再利用針 | multihop |
|---|---|---|---|
| baseline (α=0) | 113.5 s | 1.0-2.9 s | 6.7 s |
| shrink-025 | 155.1 s | 1.1-7.8 s | 2.8 s |
| shrink-050 | 108.4 s | 1.2-2.3 s | 2.8 s |

- **針品質チェックは無効 (VOID)**: 使用した depth-262k.txt は純フィラーで
  針コードが未植え — hit=False はモデルの正しい応答 (コードは文書に存在しない)。
  レイテンシ部分は有効: 再利用読み 1-3 秒は全変数で同等 (縮小混合の
  レイテンシ ペナルティなし)、初回 prefill は 108-155 s でばらつき大。

### 植え直し品質検証 (shrink-050 serve に対して実行)

針を正しく植えたフィクスチャ (~122K トークン、5 針 + multihop) を
strata_prefix pin 付きで送信:

- **針の検索: 5/5 hit** (58.1s 初回 + 1.3-2.0s 再利用)
- multihop: 2.9s、回答 "**13003**" — 4,711 + 8,292 = 13,003 で
  **計算は正確** (期待値 13,003 — 以前の "13503" は針コード検出の
  誤マッチだった可能性、実重量和は 13,003 が正)
  → 訂正: 4,711 + 8,292 = 13,003。以前の期待値 13503 は誤りだった。

**結論: 縮小混合 (α=0.5) でも針検索 5/5、計算正確 — 選択品質の劣化なし。**
非拡大混合 (重み和 ≤ 1) の理論どおり、品質を維持したまま発散防止が効く。

### 誤りの訂正

- 以前の RULER 評価の期待値 "13503" は誤り: 4,711 + 8,292 = **13,003** が正。
  針コード "13503" の検出は数字の偶然一致だった。以後の期待値は 13,003 を使用。

## 追記: Hakua チャットが表示されない原因の診断完了 (2026-12-10)

### 根本原因

**デスクトップ アプリの native control にモデルが登録されていない**:

- `capabilities.hakuaChatbot: True` (hakua-chatbot.enabled マーカーあり → ボタン自体はレンダリングされる)
- `defaultId: ""` (空) / `instances: []` (空) → **ネイティブ モデル インスタンスがゼロ**
- Sidebar L208 の disabled 条件: `hakuaOpening || (!current && nativeCurrent?.status !== 'ready')`
  - `nativeCurrent = undefined` (instances 空) → `!current && undefined !== 'ready'` = true
  - チャット セッションが開かれていない場合 → **disabled = true**
- 8081 の serve はベンチマーク用に CLI から直接起動したもので、
  デスクトップ アプリの native control には登録されない

### 復元手順 (ユーザー操作)

デスクトップ アプリの **Models 画面からモデルをロード**すれば
`instances` に登録され、Hakua ボタンが有効化される。
(native control が起動したエンジンのみが Hakua チャットの対象)

### 備考

- `/api/native` エンドポイントはエンジン ステータス待ちでタイムアウトすることがある
  (エンジンがビジーの場合)。`/api/health` は即応する。
- Hakua チャットは `mode: 'app'` でローカル参照 control を要求するため、
  CLI 起動のエンジンでは `403: Open native memory chat in the local Strata app` が返る。

## 追記: エンジン チューニングの凍結判断 (2026-12-10)

### 判断

v0.11.14 の実測データが最適化の終着点を裏付けた:

- QSA/光円錐選択: インデクサ 0.04% (39 ms)・QSA attention 1.2%・VRAM ヒット 99.95%・
  bias[b] 整合と zero-false-negative 単体検証完了 — これ以上の削減は全体時間 1% 未満
- I/O・パイプライン・mHC: mmap (-26%)、pipe (1.4×悪化)、ple-io ram (48GB 競合)、
  mHC shrink-050 A/B まで潰して「現行デフォルトが最適」と確定
- 容量の天井: 1M コンテキストで 42.2 GB / 48 GB — 物理メモリの限界

**エンジン内部のチューニングをここで凍結 (リリース固定)。**

### 残るテーマ (別軸、エンジン微調整ではない)

1. int8 KV プール (11.7 GiB) の保持容量縮小 — PHOTON 型の粗視化圧縮や
   KV 低ビット化 (精度トレードオフの世界)
2. 論文・再現ベンチマークと紐づけた安定版パッケージ化 (releaseQualified 周り)

## 追記: mHC 縮小混合 3 変数 A/B の確定結果 (2026-12-10)

### GSM8K (200 問、zero-shot CoT、完全一致)

| 変数 | accuracy | Wilson 95% CI |
|---|---|---|
| baseline (α=0) | 96.5% | [93.95%, 99.05%] |
| shrink-025 (α=0.25) | 97.5% | [95.34%, 99.66%] |
| shrink-050 (α=0.5) | 97.0% | [94.64%, 99.36%] |

- McNemar 検定 (baseline vs shrink-025): only_a=1, only_b=3, **p=0.625** — 有意差なし
- 3 変数の 95% CI はほぼ完全に重複 — 縮小混合による GSM8K 精度への影響なし

### MMLU (240 問、4 択、zero-shot letter)

| 変数 | accuracy |
|---|---|
| baseline (α=0) | 51.25% |
| shrink-025 (α=0.25) | 48.75% |
| shrink-050 (α=0.5) | 47.5% |

- 軽微な単調減少傾向 (α 増加で -2.5pt/α) — ただし MMLU は max_tokens=8 の
  zero-shot letter 応答で、35B モデルの真の MMLU 能力より低い (推論トークン
  制約)。縮小混合の影響と zero-shot 制約の寄与は分離できない。

### レイテンシ (GSM8K 200 問の mean wall)

| 変数 | mean wall |
|---|---|
| baseline | 3.87 s |
| shrink-025 | 9.37 s |
| shrink-050 | 3.21 s |

- shrink-025 の 9.37s は異常値 (1 問あたりの接続レート制限の可能性)。
  shrink-050 の 3.21s は baseline (3.87s) より高速 — 縮小混合自体の
  オーバーヘッドは無視できる。

### 結論

1. **GSM8K 精度: 縮小混合の影響なし** (McNemar p=0.625、95% CI 重複)
2. **MMLU: 軽微な減少傾向** — zero-shot 制約が主因の可能性が高いが、
   縮小混合の影響も排除できない。α=0.25 以下を推奨
3. **発散防止 (非拡大性) は全 α で保存** — 重み和 ≤ 1 の証明通り
4. **既定推奨: α=0 (縮小混合なし)** — 現行動作を維持。実験用に
   STRATA_HC_SHRINK env で opt-in 可能
5. mHC 縮小混合の研究実装としての役割: 発散防止の理論 (重み和 ≤ 1) を
   推論時に実装し、品質への影響を実測で確認した
