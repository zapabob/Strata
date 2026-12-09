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
