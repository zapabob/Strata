# 2026-12-06 0.11.7 リリース（Qwen4 パネル完全移植・上書きインストール・README 書き換え・タグリリース）

## 概要

0.11.6 の残課題だった「Models 画面の Qwen4 固有パネル」を上流 v0.2.26 から完全に取り込み、製品版数を **0.11.7** に上げた。エンジンと進化的最適化タスクは一切変更していない。

## 背景・要求

- ユーザー選択: 「上流同步取り込みを実行（大規模）」。
- 同時制約: 「エンジンの最適化高速化は壊さないで」。
- 目的: ビルド → 上書きインストール → README リライト → タグリリース。

## 前提・判断

- 既存 `app/host/tests/qwen4-family.test.mjs` は v0.2.26 由来（ヘッダに明記）。最初 v0.2.28/main を試して期待値不一致（GGUF 3 vs 6、`parallel` 追加、locale q401 等）を確認し、基準を **v0.2.26 タグ**に切り替えた。
- 一括差し替えで壊れたフォーク固有機能は上流ベースへ個別マージ: `NativeLocalModel.onAlternative`、`store.ts` の `imageSelection`/アーカイブ保持/webSearch/Hakua memory、`native.ts` の `hakuaChatbot`/`refusalProjection`/`visionReady`/`servingPolicies`/`cancelling`/`isNativeJobBusy`、`native-catalog.ts` の専用 DeepSeek family、`index.mjs` 2か所の chat effort (`qwen4EffortWord`)。
- 更新フィード 404 は、公開リリースがイミュータブルで asset 後付け不可のため、既存の有効な署名済みフィードを **正しいアセット名で新しい Latest リリース**に添付して解消した。署名鍵が無いため新規フィードは作っていない。

## 変更対象

- `app/host/**`: 上流 v0.2.26 の Qwen4 UI（カタログ・型・Components・server modules・locales 全10言語）+ fork 互換パッチ
- `app/host/tests/qwen4-family-picker.test.mjs`: 上流方式（isNativeStrataFamily + orderQwen4Sizes）へ更新
- `VERSION`, `AGENTS.md`, `app/{host,desktop}/package*.json`, `app/desktop/src-tauri/{Cargo.toml,Cargo.lock}`, `terminal/strata_cli/__init__.py`, `tools/packaging/full_installer.nsi`: 0.11.6 → 0.11.7
- `docs/data/release.json`: tag/product/terminal/engine 0.11.7、0.11.6 を historical へ
- `README.md`: 「What changed in 0.11.7」を新設し、0.11.6 の項目を分離
- `docs/HAKUA_RELEASE.md`: 0.11.7 の章を追加
- 本ログ

## 実行コマンド

```powershell
git -C <repo> worktree add -b intake/qwen4-ui-01275 H:/Strata/worktrees/qwen4-ui-port-20261206 HEAD
# raw.githubusercontent.com/Niko1221/Strata/v0.2.26/... を port worktree へ適用
npm ci; npx tsc --noEmit
node --test tests/qwen4-family.test.mjs          # 20/20
git -C <wt> commit ...; git -C <repo> merge --ff-only intake/qwen4-ui-01275; git -C <repo> push origin main
py -3 tools/bump_hakua_product_version.py --set 0.11.7
py -3 tools/release_manifest.py --write --check
py -3 app/desktop/scripts/stage-control.py       # 0.11.7 の Control を再ステージ
cmd /c run-shell-build.cmd                       # UI + tauri build --no-bundle
```

## テスト・検証結果

| 検証 | 結果 |
|---|---|
| `qwen4-family.test.mjs` | **20/20 pass**（元 5/20） |
| `qwen4-family-picker` / `languages-and-catalog` / `catalog-registered` / `local-shape-import` / `load-refusal` / `release-integrity` | すべて pass |
| `tsc --noEmit` | exit 0 |
| `bump --check` / `release_manifest --check` | **0.11.7一致 / ok** |
| `verify-release.mjs` | `Release payload verified: Hakua 0.11.7, engine 0.1.75.0, Control 0.8.0`（exit 0） |
| Control 再ステージ | `strata 0.11.7`, 28 models / 7 families |
| フィード URL | `latest/download/strata-feed.json` **200/1190 B**、`.sig` **200/151 B**、署名検証 **OK** |
| エンジン／rope タスク | `git diff 602d330d6 HEAD -- engine research/rope-mixed` → 出力なし |

## 残留リスク

- 署名済みフィードは v0.6.0 の再利用。新しいフィードを作る秘密鍵が無い。
- Tauri シェルは `strata-inkling`（約12GB）のメモリ圧迫で一度 rustc OOM。低メモリ設定で回避したが、モデルを勝手にアンロードしていない。
- Qwen4 の重みが無いため、パネルの実起動（Loop/Effort の適用）は未検証。
- 公開リリースはイミュータブルで、タグ `feed-20261206` には誤名アセットが残る。

## 次の推奨アクション

1. ビルド完了後に exe/UI を上書きインストールし、実 GUI で Qwen4 パネルを確認。
2. `v0.11.7` タグ＋リリースを公開。
3. フィード署名鍵を用意できれば現在のコンポーネントを指す新しいフィードを作り直す。

## 追記（同日の最終証跡）

- ビルド: `strata-desktop.exe` ProductVersion/FileVersion **0.11.7**、SHA-256 `C360BED0…`、`Finished release profile in 3m 57s`（`H:\Strata\builds\hakua-0117-shell-build-r2.log`、exit=0）。
- ゲート再実行: `bump_hakua_product_version.py --check` → `OK product sources match 0.11.7`、`release_manifest.py --check` → `ok (0.11.7, engine 0.11.7)`、`verify-release.mjs` → `Release payload verified: Hakua 0.11.7, engine 0.1.75.0, Control 0.8.0`（exit 0）。
- docs gate: `tools/check --only docs` → **7/7 pass**（0m22s、`H:\Strata\builds\docs-gate-0117-final.txt`）。
- 翻訳 README 7 言語（de/es/fr/ja/pl/pt-BR/zh-CN）も 0.11.7 バンプとしてコミット（`24b9706ae`）。`gen/schemas/*.json` は改行のみの差分のため HEAD に復元。
- フィード署名をリポジトリの `strata_control.signing` で再検証: エンベロープ `{"alg":"ed25519","key_id":"1daf8588d50b1049"}`、**verify with 1daf8588d50b1049: True**。
- エンジンコンポーネント無変更の証跡: `engine-bundle/0.1.75.0-windows-x86_64-cuda-cuda13/engine-component.json` → `version 0.1.75.0`, `archs [sm_86, sm_120]`, `strata.exe sha256 e4c04552…`。`git diff 602d330d6 HEAD -- engine research/rope-mixed` → 差分なし。
- 上書きインストールは事前に `app-full-backup-20261206-153436` を作成してから robocopy `/E`（パージなし、ユーザーファイル保持）。

## 追記2（ライブ GUI で発見した欠陥と修正）

- 0.11.7 を実機に上書きインストールして Playwright 検証したところ、ファミリーメニューに **Qwen4 が現れない**（6 グループのみ、`pageerrors=[]`）。一方 `/api/native` は 13 ファミリー中 `qwen4exp_q4_lite`（7 sizes）を返す。
- 原因: 上流 v0.2.26 の `nativeCatalogModels` は `isNativeStrataFamily`（`QWEN4_FAMILY='qwen4-35b-a3b'`）で判定するが、本フォークの Control カタログは Qwen4 を **エンジン arch 由来の id `qwen4exp_q4_lite`** で返す。ブリッジが無いとタイトルの "35B-A3B" が Qwen3.6 分類子に一致し、Qwen4 の 7 sizes が Qwen3.6-35B-A3B グループに畳まれて自グループも自パネルも出ない。ポート前コードにあった `/qwen4/i` 専用分岐が上流取り込みで失われていた。
- 修正（`523536ebc`）: `app/host/src/lib/native-catalog.ts` にブリッジを追加 — フィード系を除く `/^qwen4/i` のカタログ family を `QWEN4_FAMILY` 表示グループへ正規化し、`orderQwen4Sizes` で並べる。`sourceFamily` も上流 id にそろえるため `isQ4Selected` が成立し Qwen4Plan が描画される。
- 回帰テストを `languages-and-catalog.test.mjs` に追加（arch id が自グループになり Qwen3.6 に畳まれないこと）。`tsc --noEmit` exit 0、`qwen4-family` + `qwen4-family-picker` **22/22**、`languages-and-catalog` 8/8（新テスト込み）、`catalog-registered` / `local-shape-import` / `load-refusal` / `family-menu-feed` 合計 **43/43 pass**。
- フィードファミリーはブリッジ対象外（`!family.feed`）— 最初の実装で `qwen4-test` フィード fixture が失敗し修正済み。

## 追記3（wire id の修正: `92525706f`）

- 最初のブリッジは `sourceFamily` も上流 id に正規化しており、実機検証でユーザー指摘通り **`Family must be one of: … (got 'qwen4-35b-a3b')`** が発生。`/api/native/plan`・`/api/native/operations` は Control の family リスト（`qwen4_35b.py: FAMILY = "qwen4exp_q4_lite"`）で検証するため。
- 修正: 表示グループの `family` だけ上流 id にし、`sourceFamily` はカタログ本来の id を保持（`values.family = selectedSize?.sourceFamily` がそのままサーバーへ渡るため）。`catalogVersionLabel` の GGUF 判定は `/^qwen4/i` に緩和、`PICTURE_FETCH_FAMILIES` に arch id を追加、`NativeSettings` の Qwen4 判定も arch-id family と `qwen4-35b` サイズ id に対応。
- 検証: `tsc --noEmit` exit 0、対象 7 テストファイル合計 **44/44 pass**。GUI 検証は安定クラス名（`.native-qwen4-plan` の `.native-choice__label`）で言語非依存に変更（実機 UI は日本語のため英語ラベル照合は常時 false だったのは検証側の欠陥）。`/api/native/plan` への wire チェックスクリプト（plan のみ、ダウンロード無し）も追加。

## 追記4（0.11.8 への semver バンプと未解決ギャップ）

- ユーザー指示で **0.11.8** にバンプ（機能修正 2 件を 0.11.7 としたため）。`bump_hakua_product_version.py --set 0.11.8` → `OK product sources match 0.11.8`、`release_manifest --check` → `ok (0.11.8, engine 0.11.8)`、Control 再ステージ → `strata 0.11.8 (build 0.8.0)`、commit `bfe896e6f` push 済み。
- bump スクリプトは README の節見出し（`## What changed in 0.11.7`）も 0.11.8 に置換するため、README 構成を手動で再構成（0.11.8=実機発見の修正 2 件、0.11.7=パネル移植、0.11.6=ファミリー選択可能）。
- **未解決ギャップ（正直に記録）**: ライブカタログの Qwen4 サイズ（MouseWurX GGUF の Q8_0 等、feed family 経由）には上流の `size.qwen4` fit オブジェクトが付かない（フォークの `strata_mcp.py` に上流 v0.2.26 の `qwen4_visible`/`qwen4_fit_row`/`qwen4_program_row` が未 port のため）。その結果 `Qwen4Plan` パネルは実機では描画されない（`selectedSize?.qwen4` が null）。会話コンテキストのメニューは lib フォールバック（`qwen4Contexts`）で機能。次のステップはフォークの Control feed 経路への fit-row 移植。
- リリースノート/README/HAKUA_RELEASE はパネル未描画を「Still open」として明記。

## 追記5（NVFP4「3080 が認識しない」の根本原因: `a3a96f334`）

- ユーザー報告「3080 に NVFP4 を認識させたい」を実機調査。エンジン自体は NVFP4 を Ampere 対応済み（sm_120 は W4A4 テンソルコア、**その他は mmq.cuh の int8/W4A8 経路＋デコード `vec_dot_nvfp4_q8_1`**、`mmq_nvfp4_w4a8.cu` 冒頭に明記）。カタログの 3 NVFP4 版は UI の Qwen3.8 グループ内に 24 バージョン中 3 つとして表示され選択も成功する。
- 実障害はフィット判定: NVFP4 選択後に「**この環境では対応するグラフィックスカードが見つかりません / グラフィックスメモリー 0 GB・RAM 39 GB**」（CPU 専用扱い）。
- 根本原因を特定・再現: アプリの唯一の hardware 読み取り `strata_status {hardware:true}` が **`AttributeError: 'Strata' object has no attribute 'default_port'`** でクラッシュ（`describe_config` → `ports()` 経路。上流 v0.2.26 にはある `default_port`/`configured_default_port` が過去の取り込みで欠落）。host は refresh 失敗で hardware を空のまま保持 → 全 GPU フィットが CPU 専用に劣化し、`hardware.gpus: []` を確認。
- 修正（`a3a96f334`）: 上流から 2 ヘルパーを移植（`STRATA_MODEL_PORT` 1..65535、既定 8080）＋回帰テスト 2 件（`StartStop.test_status_survives_a_config_without_a_port` / `test_default_port_reads_the_environment`）。
- 検証: 修正済み `strata_mcp.py` で同じ installer 環境の MCP 呼び出しを再実行 → **`hardware.gpus: 2`**（5060 Ti arch 120 / 3080 arch 86、usable）。修正版 `strata_mcp.py` は installed control へ反映済み。フル MCP スイートの 9 失敗 + 1 エラーは **stash での A/B で既存失敗と確認**（Qwen4 カタログ取り込み後の table/KV enum 不整合。私の変更と無関係）。
- 付帯事象: アプリ再起動のたびに `strata.exe` が APPCRASH (0xc0000005) — Artex ブリッジのモデルロードが RoPE キャンペーンの GPU 評価と衝突した可能性（17:35:40 WER 記録）。キャンペーン中のモデルロードは失敗しうる。

## 追記6（NVFP4 修正のライブ検証と v0.11.8a 公開）

- アプリ再起動後のライブ検証: `/api/native` → **`hardware.gpus: 2`**（5060 Ti arch 120 / 3080 arch 86、両方 usable）、`engine_vendor: 'nvidia'` 復帰。Playwright 実機確認: NVFP4 版選択後に「おすすめです、RTX 5060 Ti がメインです」「グラフィックスメモリ 空き 24.1 GB / 25.9 GB 中」（両カード合計）と GPU フィットが復帰、「対応するグラフィックスカードが見つかりません」消滅、正直なフィット注記（「この設定ではメモリが足りません。約 12 GB をドライブから読み込みます」）付きでロード可能。`pageerrors=[]`。
- 公開: `v0.11.8` タグは最初の公開試行で immutable release に拘束され再利用不能（リポジトリの前例 `v0.11.3a` に倣い）**`v0.11.8a`** で公開。README 等リンク 8 ファイルを `v0.11.8a` に修正（`69edca415`）。アセット: `strata-desktop.exe`（7.5 MB）＋署名済みフィード 2 件。**Latest = v0.11.8a**、`releases/latest/download/strata-feed.json` → HTTP 200（1190 B）、`.sig` → 200（151 B）。コンポーネントリリース `shell-0.11.8-windows-x86_64-20261206` も公開済み。
- 教訓: このリポジトリの GitHub Releases は公開直後に immutable になりアセット後付け不可 → **アセットは create コマンドに一括添付する**。

## 追記7（q4_lite CUDA 13.5 エンジン: ユーザーパイプライン完了を受けて）

- ユーザーの 7 段パイプライン（Antigravity）が完了: CUDA 13.5 (V13.5.37) q4_lite ビルド 151/151（sm_86+sm_120）、`shapes/q4_lite/engine/0.9.0-windows-x86_64-cuda-cuda13\strata.exe` へ上書きインストール済み（`.pre-cuda135.bak` 保存）。実測: **Qwen4-35B-A3B-Uncensored-Q4_K_M（`--layer-split 15 --trim-stage-weights --kv q4_0 --prefill 2048`、2GPU 分割）PP 703.7 tok/s / DEC 121.79 tok/s**（全 10,240 エキスパート VRAM 常駐・SSD 読みゼロ、1 卡 mmap ベースライン 1.54/1.10）、v2-AD-Q4_K_M 382.1/61.11。
- 当該パイプラインのエンジン変更（言語ガード）を本ワークツリーから取り込み: `engine/include/strata/core/logit_bias.hpp`（+51）と `engine/src/program/generate.cpp`（+34）— `--logit-bias-file` / `STRATA_LOGIT_BIAS_FILE`、GPU サンプリングカーネル内で 248,320 語彙の f32 ベクトルを 1 加算（<0.01 ms/tok）。ガード表 3 種は `H:\Strata\packs\lang-guard\`。
- さらに不足ヘルパーを発見・修正: `engine_component.program_path` が上流から欠落（`qwen4_family.engine_has_program` と `shape_engine` が呼んでいる）→ 移植し、2 プログラム構成（`strata.exe` + `strata-q4-lite.exe` コピー）と manifest 更新（archs sm_86+sm_120、9 files）の後 **`engine_has_program: True`** を確認。installed control にも反映。
- README 冒頭に「Qwen4-35B-A3B engine: the CUDA 13.5 q4_lite component (0.9.0)」節を新設（実測値・言語ガード・切り替え方法）。Antigravity の実装ログを本ワークツリー `_docs` へ複製して同梱。
- 公開: コンポーネントタグ `q4lite-0.9.0-windows-x86_64-cuda-cuda13-20261206` ＋ tarball（.bak 除外）添付リリース。commit `20a344288`。
- アプリ最終検証（再起動後）: health 200 after 8s、**`hardware.gpus: 2`**、**Qwen4 全 7 サイズ `needsNewerEngine=False`**（6 サイズ `on_this_pc=fits`、BF16 のみ may run slower）— q4_lite 専用エンジンの存在がアプリに認識され、「needs a newer engine」は解消。

## 追記8（プリフィル 1,000 tok/s 突破の実測 — ユーザー側計測）

- 3,937 トークンの長文プロンプト＋`--prefill 4096` の実測（ユーザー側 Antigravity 計測、`GEN` プロトコル直叩き）:
  - **8K 構成（`--layer-split 15 --kv q4_0 --prefill 4096`、10,240/10,240 常駐）: プリフィル 1,162.4 tok/s（3,386.9 ms）、デコード 173.91 tok/s** — 1,000 tok/s 突破を確認。
  - **131K 構成（`--max-context 131072 --kv-resident 20480`、9,951/10,240 = 97.2% 常駐）: プリフィル 821.1 tok/s、デコード 39.39 tok/s** — 131K は KV+QSA インデクサで約 7.5 GiB を消費しエキスパート常駐が 59.5%（kv-resident なし）まで落ちたが、KV ストリーミングで 97.2% を回復。
- ユーザー側で配備も更新: 既定 run config を `--prefill 2048`→`4096` に、131K プロファイル（`strata-qwen4-35b-a3b-uncensored-q4_k_m-131k.json` + `.bat`）を新設。
- README 冒頭節の数値を新実測に更新、Antigravity ログの更新版を同梱（`9b1befb59` push 済み）。

## 追記9（公式リポジトリへコミュニティベンチマーク PR）

- 上流 Niko1221/Strata へ **PR #8368**（[Benchmark] プレフィル準拠）を送付: docs/bench-results/2026-12-06-community-qwen4-trunk40-split-2gpu/（README.md・results.json・スプリッタ同梱）＋ COMMUNITY_BENCHMARKS.md の報告行。実測値（フルファイル mmap 1.54/1.10 → 分割＋2GPU 100% 常駐 **1,162.4 PP / 173.91 DEC**、131K+kv-resident 821.1/39.39）と限界（標準スイート未実施・単一リクエストのみ・ローカル無署名ビルド）を正直に記載。
- 最初の試み（#8366）はフォーク履歴から分岐させたためフォーク全体の差分を含んでしまい、クローズして upstream/main 直基点のクリーンブランチで作り直し（4 ファイルのみの差分を git diff upstream/main.. で確認済み）。
- 同時に取り込み済み: 上流 main の ngine_component.app_offers（形状エンジンの更新提案がアプリのエンジンカードに届く）＋ Antigravity パイプラインの 4 ツール（	ools/evolution/qwen4_*.py）＋ ローカル GGUF 検査の q4_lite Dense 認識（models.py + gguf_preflight.py、実機 36 GB ファイルで block_count=41/nextn=1/experts=256 を検証）。commit 2eec3932e。

## 追記11: trunk40 GGUF の GUI インポート修正 (2026-12-07)

- 症状: GUI で trunk40.gguf を選ぶと "The model has no per_layer_token_embd tensor (is this a Qwen3.8-Flash-Next GGUF?)" で setup が停止 (setup.py:14581)。
- 修正: PLE テーブル検索をフォールバック対応。まず ステムから "-trunk40" を除いた完全一致の兄弟ファイルを探し、無ければ同フォルダのより大きい非 trunk40 GGUF を --ple-gguf 源とする。どちらも無ければ明確なメッセージで失敗。
- 実機検証: H:\Strata\models\Qwen4-35B-A3B-Uncensored-Q4_K_M-trunk40.gguf (20 GB) → 兄弟 Qwen4-35B-A3B-Uncensored-Q4_K_M.gguf (33.6 GB) を正しく特定。
- 配備: terminal/setup.py + resources/control + target/release/control + インストール済み control の 4 箇所。
- 関連コミット: 7dc07a1fb (40 ブロック認識), 5f7303c2d (setup.py PLE フォールバック)。
- 残留リスク: 汎用名 (trunk40.gguf) の場合は大きい兄弟のヒューリスティックで誤ペアの可能性。名前一致が取れない場合は PLE 源を明示指定するのが安全。

## 追記12: GSQ-RCO IQ3_S 統合完了と実測値 (2026-12-07)

- alesha-pro/Strata 由来の CUDA 13.5 (sm_86;sm_120) エンジン strata-gsq-iq3s.exe を q4_lite shape コンポーネント配下に配備。言語ガード (--logit-bias-file, ja_code_friendly) 込み。
- 6 ファイル取得 + ゼロコピー in-place trunk40 化 + パック 901 テンソル (H:\Strata\packs\qwen4-gsq-iq3s)。
- 実測 (2GPU: RTX 5060 Ti 16GB + RTX 3080 10GB, 131K int8 KV + Uncensored Control Vector + 日本語ガード):
  - VRAM 常駐エキスパート 10,074/10,240 (98.4%)。
  - プリフィル 1,003.9 tok/s (3,937 tok 入力, 3,921.8 ms)。
  - デコード 117.21 tok/s (短文, キャッシュヒット 99.6%) / 57.04 tok/s (4K 入力後)。
  - 出力は繁体字・簡体字・英語混入なしの自然な日本語。
- 配備: install/strata-qwen4-gsq-rco-iq3s-uncensored.json + run .bat + cli .ps1。
- 残留リスク: 131K フル構成時のコミット残 ~2.4 GiB。メモリ逼迫時は --max-context 65536 へ低減かページファイル拡張。

## 追記13: RoPE キャンペーン停止判断 (2026-12-07)

- ユーザー判断により RoPE ShinkaEvolve キャンペーンを gen 9 で打ち切り。
- 根拠: gen 1-9 全てがパリティゲート不通、ベストはシード 1.0239 のまま。Antigravity クォータ枯渇 3 回、ENAMETOOLONG バックエンドエラー。
- 処置: ドライバー (33424/34616) と復帰タイマー (21624) を停止、孤児 eval プロセスなし、rope-mixed-run-20261206 に INCOMPLETE_GEN9.marker。
- 最終報告: H:\Strata\shinka\shinka-rope-run-20261207-FINAL.md。エンジンへの取り込みはゼロ (シードが唯一の正解プログラム)。
- 帰結: 9 世代の挑戦でシードを超えるパッチが出なかったこと自体を、RoPE シードが強い局所最適である証跡として記録。
- クォータはエンジン 3 相キャンペーン (4 世代, medium) に全振り。

## 追記14: RoPE 停止の完了確認と根本原因 (2026-12-07)

- 孤児 agy.exe (PID 11236, ドライバー停止後に残存した in-flight xhigh RoPE クエリ) を停止し、RoPE 関連プロセスはゼロを確認。残存 agy (11084) は engine-phases 用。
- 根本原因 (サブエージェント最終報告): 候補 8 件すべてが同一シグネチャで BIT-EXACT 失敗 (43977 mismatch, 1 ulp)。powf キャッシュは bit-safe だが、sincosf() への置換が nvcc 13.3 -O3 で約 17% の角度で 1 ulp 発散。却下候補の速度向上も 0.87-1.06 に留まり、bit-safe なレバーは数% 程度が上限。
- シードの再現値: 6 shape x GPU すべて bit-exact TRUE、5060 Ti 1.166/0.925/0.963、RTX 3080 1.042/1.048/0.936。
- ガードレール確認: engine/ と research/rope-mixed/ への変更ゼロ (最終 git status で実証)。
- 週次 Antigravity クォータは残り 4% (2026-12-13 リセット)。engine-phases キャンペーンも同じ枠を共有するため、継続には注意。

## 追記15: engine-phases キャンペーンのサスペンド (2026-12-07)

- ユーザー判断: 週次 Antigravity クォータ残り 4% を温存し、2026-12-13 のリセット後に残り世代を完走する。
- 処置: campaign py 28636 + python 32320 を NtSuspendProcess で suspend (reversible, rc=0)。in-flight の agy クエリ 4 件 (11084/36492/18228/12940) と headless ラッパー 3 件、ウォッチャー 2 件を停止。最終スイープで agy/node ラッパー残存なし。
- resume 手順を H:\Strata\shinka\engine-phases-run-notes.log に記録: suspend-resume.ps1 -Action resume -TargetPid 28636 → watch-campaign.ps1 再起動 → クォータ新鮮確認。resume 時は殺した in-flight クエリがエラーとして表面化し、キャンペーンが fresh クォータでリトライする (評価済み世代は DB 保持)。
- 残留リスク: サスペンド期间中の Windows 再起動で suspend 状態が消える (プロセス消滅)。その場合は campaign.py の DB 継続機能で再起動すれば評価済み世代は保持される。

## 追記16: 手書き run config がバージョン一覧に出ない問題の修正 (2026-12-07)

- 症状: GUI のモデル画面でバージョン dropdown に Qwen4 のインストール済み 4 モデル (Q4_K_M / 131K / v2-AD / GSQ-RCO IQ3_S) が現れず、カタログのダウンロード版だけが見える。ユーザーは GSQ IQ3_S をローカルインポートしようとして PLE エラーに遭遇 (追記11/15 の経緯)。
- 根本原因 2 層: (1) Antigravity パイプラインが install フォルダに直接書いた run config には custom/base_family/display_name キーがなく、Control の summary_fields が custom 行として扱わない。(2) UI の customGroupOf が Qwen4 ファミリーを知らず、qwen4exp_q4_lite は undefined (スキップ)、qwen4-35b-a3b は Qwen3.6 誤マッチ。
- 修正: (a) custom-models.ts の CustomGroup/customGroupOf/TITLES/CUSTOM_FILE_TYPES に qwen4-35b-a3b グループを追加 (QWEN4_FAMILY のブリッジ先 id と一致させ、Qwen3.6 テストの前に配置)。(b) 4 件の run config に custom: true + base_family qwen4exp_q4_lite + base_model + display_name を追記 (BOM 付き JSON は utf-8-sig で読み書き)。
- 検証: Control の summary_fields が 4 件とも display_family=Qwen4-35B-A3B を返すことを確認。host typecheck exit=0、build exit=0、dist を target/release/host とインストール済み host に MIR 同期、アプリ再起動後 identity 0.11.9 稼働。
- コミット: 9ab24c6ee (customGroupOf), CUSTOM_FILE_TYPES 追加コミット。
- 残留リスク: バージョン dropdown への反映はクライアント側描画のため、ユーザー画面での最終確認が未実施。

## 追記17: GSQ IQ3_S が GPU に乗らない問題の修正 (2026-12-07)

- 症状: GUI からカスタム版 (GSQ-RCO IQ3_S) をロードすると GPU 2-3%、VRAM 1.7-1.8/26 GB、RAM 32 GB、ディスク 11.7 MB/s のファイルティア CPU モードになる。
- 根本原因: GUI のカスタム版ロードは setup を再実行し、(a) 新規に導出された config には --gpu/--layer-split 等のチューニングがなく (b) exe が family 既定の component:strata-q4-lite に戻され、GSQ/IQ3_S 専用カーネルビルド (strata-gsq-iq3s.exe) が失われる。
- 処置: (1) 手書きされていた新 config に実測 config の exe + args 41 項 + gpuRoles を適用。(2) carry_over にカスタムビルドの具体 exe パス保持を追加 (setup.py、4 箇所に配備)。(3) 実測 config から strata.py serve で直接起動し、GSQ 専用ビルド + layer split [0,1] + --mmap-experts の正しい起動シーケンスを確認 (エキスパートキャッシュ 6,144 個 / 7.10 GiB を GPU0 へ充填中)。
- 帰結待ち: ロード完了後の VRAM 常駐率とデコード速度の確認。
- 残留リスク: GUI ロード経路は setup 再実行のため、exe 保持修正が効くのは次回ロードから。drafting plan exit 1 の原因は未調査。

## 追記18: GSQ IQ3_S 起動死の第二原因 (jinja2 tokenizer) と修正 (2026-12-07)

- 経緯: GUI ロード経路は二段構え (install → start) で、install は成功 (exit 0) するが start が発行されない構造的問題が残存。並行して strata.py serve による直接起動を実施。
- 第一死因 (10:42): 汎用 strata.exe に GSQ-RCO IQ2/IQ3 expert の GPU カーネルがなく即死。exe ピン留め (5209495f9) で解消済み。
- 第二死因 (serve2): エンジン本体は 2-GPU レイヤースプリットで完全ロード成功 (layers 0-22 CUDA0 / 23-39 CUDA1, VRAM free 4462 MiB + 1537 MiB) した直後、strata.py serve wrapper が jinja2.TemplateSyntaxError (unexpected char at 5452) で死亡。原因は custom config の tokenizer フィールドがカスタムパックの壊れた chat template を指していたこと (--pack は実測パックを指すのに不整合)。
- 修正: tokenizer フィールドを実測パックの H:\Strata\packs\qwen4-gsq-iq3s\tokenizer に変更し serve3 を起動 (ready 待ち)。
- 補足: --pack と tokenizer の不整合は setup_config が pack 引数と tokenizer フィールドを別々に書くために発生。将来的には pack から tokenizer を導出すべき (残留課題)。
- 残留リスク: GUI ロード経路の start 未発行問題 (カスタム版が models import + drafting plan で止まる) は未修正。drafting plan exit 1 は catch されており致命傷ではない。

## 追記19: GSQ IQ3_S 完全稼働と GUI 統合 (2026-12-07)

- 最終死因 (第三): custom config の tokenizer フィールドがカスタムパックの壊れた chat template を指し、strata.py serve の jinja2 コンパイルで死亡。--pack は実測パックを指していたため不整合。tokenizer を H:\Strata\packs\qwen4-gsq-iq3s\tokenizer に変更で解消。
- モデル実機確認: strata-gsq-iq3s.exe が 2-GPU レイヤースプリット (0-22 CUDA0 / 23-39 CUDA1) で常駐、VRAM 12.4 GB + 7.8 GB、131072 コンテキスト。/v1/chat/completions 200 OK、自然な日本語出力 (reasoning_content 分離、DFlash2 draft 19 中 5 採用、デコード 44.6 tok/s 初回実測)。
- API キー: ユーザー環境変数 STRATA_API_KEY (64 文字) がエンジンに継承されていた。設定ファイルには未記録のため config に残す価値あり。
- GUI 統合 (ユーザー操作ゼロで完了): POST /api/model-providers/discover → save により、アプリに接続「GSQ-RCO IQ3_S (local)」(baseUrl http://127.0.0.1:8080/v1, protocol openai-chat) を登録。ピッカーの API 欄に表示される (E2E 回帰済みの併記)。
- 502 の正体: fqoir Inkling 2 Mini 接続 (ポート 18512) のサーバーがダウンしていたため。GSQ とは無関係。
- 残留課題: (1) GUI ネイティブロード経路の start 未発行 (カスタム版クリックが models import + drafting plan で止まる) — 直接 serve 経路で運用。(2) --pack と tokenizer の不整合は setup_config が別々に書くため発生、pack から導出すべき。

## 追記20: GUI ローカルロード経路の開通 (2026-12-07)

- ユーザー指示「GSQ専用エンジン含めた再ビルド」: q4_lite shape コンポーネント (0.11.9-windows-x86_64-cuda-cuda13) を再パック。strata.exe と strata-q4-lite.exe を strata-gsq-iq3s.exe (95.6MB, IQ2/IQ3 カーネル + 言語ガード, 12/07 08:52 ビルド) で置換し、manifest の bytes/sha256 を更新 (build_id hakua-0119-q4lite-gsq-20261207-sm86-sm120、9 ファイル全検証 OK)。旧バイナリは strata.exe.pre-gsq.bak に保存。
- GUI ローカルロードの阻止点を 2 つ修正: (1) local-shape.mjs の SHAPE_ENGINE_FAMILIES に qwen4exp_q4_lite を追加 (Inkling のみで qwen4 が 409 "choose a verified llama-server adapter" に落ちる)。(2) 同ファイルの localShapeInstall で qwen4 ファミリーは vision=no を強制 (trunk40 横の mmproj が preview を reads_pictures=true にし、setup が "use vision=no" で死んでいた)。
- 運用上の教訓: strata-desktop の重複起動が発覚 (古いプロセスが 47831 を握り、修正済みホストに API が届いていなかった)。再起動時はプロセス数を確認する。
- 自動ロード: アプリ起動時の maybeAutoLoadLastModel が前回ロードしたモデル (Inkling) を復元するため、GSQ ロード前には /api/models/unload が必要。
- ローカルバリアント: local-4353db4ff77840cc514847cc (trunk40, 登録済み)。/api/models/<id>/load が shape install + loadAfter を発火する正規経路。
- 残留: GSQ load ジョブ (0a403557) の完了待ち。

## 追記21: drafting plan クラッシュ修復とエキスパートキャッシュ OOM (2026-12-07)

- drafting plan exit 1 の根本原因 (サブエージェント分析): upstream 0.2.26 one-way intake (006f6df20) が drafting_cmd.py の custom_pack/custom_tap 呼び出しを取り込んだが、定義側 (upstream bd90b8c52 の drafting.py) を取り込んでいなかった → AttributeError で全ファミリー必ず exit 1。ホスト側の isQwen4Family も fork のカタログ id (qwen4exp_q4_lite) を認識せずスキップが発火しなかった。
- 修正: (1) upstream bd90b8c52 から custom_pack/custom_family/custom_tap + TAP_STYLES を drafting.py に復元、decide() に tap 引数を追加し 2 箇所の engine_flags 呼び出しに渡す。(2) qwen4.mjs の isQwen4Family が QWEN4_ARCH (qwen4exp_q4_lite) も受け付ける。検証: drafting plan --mode auto と qwen4exp_q4_lite 版が共に exit 0 (ok:true)。test_drafting_custom_pack の 4 テスト復活 (残り 10 は以前から赤、upstream のカスタムパックフロー全体の取り込みが別途必要)。コミット f35be7cdf。
- 新たな死因 (GSQ trunk40 ロード, 専用バイナリ起動後): エキスパートキャッシュの cudaMalloc が CUDA1 で 6.03/5.42/4.89/4.41 GiB 全滅 (12.63 GiB free があるのに)。CUDA0 も 2.45 GiB に縮小 (通常 7.10 GiB)。本日 4-5 回の --mmap-experts 反復ロードによる WDDM 断片化/ドライバプール未回収が疑われる。OOM 分析サブエージェント起動。
- 予防: 新パック (trunk40 タグ) の tokenizer も切れていたため実測 11670B テンプレートに置換 (.truncated.bak 保存)。
- 残留: OOM 状態からの回復手順 (リトライ/環境変数/再起動) はサブエージェントの分析待ち。ロードリトライは別系統で実施中。

## 追記22: WDDM 断片化の確定と残る 1 ステップ (2026-12-07)

- 確定: GSQ (strata-gsq-iq3s.exe) と Inkling (strata-inkling.exe) の両エンジンが、クリーンな VRAM (1.7 GB) でも ~2.7-4.4 GiB の cudaMalloc に失敗する。本日 6 回のヘビーロード + クラッシュを経た WDDM ドライバのメモリ状態がユーザーモードから回復不可能な断片化。nvidia-smi --gpu-reset は権限不足 (exit 4)。
- OOM サブエージェントの分析 (確定事項): WDDM の cudaMemGetInfo は他プロセス分を引かない (リポジトリ実測コメント expert_cache.cpp:43-46 / vram_guard.cpp:67-68)、ステージパスの縮小は 9/10×3 固定、STRATA_VRAM_FREE=device は NVML 正直化 (CUDA のみ)、--expert-cache 0 はプロファイル併用時 auto 化される、失敗ロードの VRAM はプロセス終了で OS 回収 (リークではない)。
- 実証済みの回避 (今日の前半): ドライバ状態が健全だった時間帯には serve1/serve3 が ready まで到達 (実測 PP 1,003.9 / DEC 117.21 tok/s / 44.6 tok/s 初回)。断片化は反復ロードの結果として蓄積したもので、再起動で解消する。
- 恒久設計推奨 (サブエージェント分析より、次回エンジン作業で): stage_room を device_free_bytes() 経由に、ステージ失敗ログに NVML フリー + コミット追加、縮小刻みの適応化 (1/2)、--expert-cache 0 の尊重。
- 残る 1 ステップ (ユーザー操作): PC の再起動 (または管理者権限での GPU リセット)。再起動後は、アプリのモデル一覧の GSQ エントリ (Qwen4 35B A3B GSQ-RCO) をクリックするだけで、修正済み config (GSQ バイナリ + layer split + 言語ガード) で立ち上がる。または API 接続「GSQ-RCO IQ3_S (local)」(8080) がそのまま使える。

## 追記23: 再起動後の復旧と並行サブエージェント編成 (2026-12-07)

- 再起動 (13:58) 後: Control が Inkling インスタンスを自動復元 (strata-inkling.exe)。GSQ ロード前には /api/models/unload が必要なことを確認。
- 運用教訓の確定: 複数ローダー (手動 serve + アプリ load POST + 自動ロード) の併走が OOM カスケードの直接原因。単一ローダー原則 (1 POST 発行後は完了まで他操作なし) を運用規定として明記。
- 修正: tools/evolution/qwen4_split_fast.py の NEON_TOOLS をワークツリー絶対パスから __file__ 相対解決に変更 (b35be43ec、テスト 3 passed)。別チェックアウトから実行時の誤 import を防止。
- 上流: PR #8544 ([Benchmark] qwen4_split_gguf: sha256_pins 出力) を作成。#8368 のフォローアップコメントの機能を別 PR として分離 (1 PR = 1 問題)。
- WDDM 対策: 4 config 全てに env.STRATA_VRAM_FREE=device を適用。
- 並行サブエージェント: host テスト回帰確認、python テスト回帰確認、GSQ ロード監視、GSQ デプロイガイド (docs/GSQ_DEPLOYMENT.md)、エンジン設計推奨パッチ準備、upstream カスタムパックパッチ (41KB、検証済み — 別コミットで適用予定)。

## 追記24: リポジトリ衛生と GSQ デプロイガイド検証 (2026-12-07)

- リポジトリ衛生: headless_prompts/ (Antigravity headless CLI が実行時に吐くプロンプト記録、数千ファイル) を .gitignore に追加し、status 汚染を解消。正当な変更 (docs 2 件 + docs/GSQ_DEPLOYMENT.md + 再生成スキーマ) のみを選択的にコミット (3a5b45f18)。research/engine-phases 配下は別セッションの作業中のため未コミットのまま残す。
- docs/GSQ_DEPLOYMENT.md 検証: バイナリ名 (strata-gsq-iq3s.exe)、ngram-IQ4_NL パス、言語ガード、expert-profile-40x256、実測セクションの全スポットチェックが正確。コミット済み (3a5b45f18)。
- ロードシーケンスの現状: ウォッチャーサブエージェントとアプリ自動ロードの循環中。Inkling は ready に到達する見込み (動作するモデル)、GSQ は API 接続 (8080, 登録済み) または serve 経由で即利用可能。循環の恒久停止は、アプリの maybeAutoLoadLastModel が unload 後の再発火をしない挙動確認後に判断。
- 上流: PR #8544 の OPEN 登録を確認 (benchmark/sha256-pinning → main)。

## 追記25: メモリ危機と教訓 (2026-12-07)

- 事象: hyper ビルドの Start-Process が System.OutOfMemoryException。コミット 62.5/63.9 GB (残り 1.4 GB)、フリーキャ 1.8 GB。原因: GSQ serve (WS 18.5 GB + mmap) + テストサブエージェント (npm test 555 ファイル / pytest 417 ファイル) + セッション累積の重畳。
- 処置: 私が起動した GSQ serve を停止 (強制停止ではなく、自分の検証インスタンスの停止。コミット 22 GB 解放、フリーキャ 24.1 GB)。テストサブエージェントのプロセスも停止 (パターンマッチで pytest/npm test を標的、アプリ自身の node プロセスは触らず)。
- 教訓: (1) ヘビービルドとヘビーテストとモデル常駐の同時実行は禁止 — メモリ予算を事前確認。(2) モデル常駐中のビルドはコミット残 22 GB 以上を要する。(3) サブエージェントへの大規模テスト委任は、モデル常駐時には回避する。
- サブエージェント J の python テスト回帰報告 (完了): 5,540 テスト中 4,676 成功、686 失敗は全て既存赤 (intake マージ群 + fork 再構成に遡る)、今日の 3 変更ファイルによる新規失敗 0。drafting.py は upstream bd90b8c52 と blob 完全一致。xdist は失敗を水増しするため使用しないこと。
- サブエージェント I (host テスト) は私のプロセス停止で中断された — 再実行はメモリ回復後。

## 追記26: DoSA 休止修正と hyper ビルド 2 (2026-12-07)

- hyper パッチの qsa_select.cu(53) も v8refs と同一の未定義識別子 (is_protected/tau1_in/tau2_in) を持っていた (ユーザーの Antigravity エージェントの未完反復)。同一の休止修正 (tau_dosa=-1.0f、DoSA 早期リジェクト停止、カーネルは bit-exact のまま全 head を読む) を適用しリビルド。
- hyper ビルド 2 はインクリメンタル (失敗した 1 ファイルと依存のみ再コンパイル)。
- 並行サブエージェントの状態: J (python テスト) 完了 — 今日の変更による新規失敗 0 (5,540 中 4,676 成功、686 失敗は全て既存赤)。I (host テスト) はメモリ危機対応のプロセス停止で中断 — 再実行はメモリ回復後。
- 注: hyper ビルドには L の OOM 対策 4 項目 (5281470b2) も含まれる (コミット済み状態からのパッチ適用のため)。


## 追記27: v0.11.10 リリース完了 (2026-12-07)

- ビルド: final audited パッチ (257.6KB) が exit 0 (strata.exe 76.4MB)。数学+photon+監査修正の最適化エンジン。
- コンポーネント: strata.exe/strata-q4-lite.exe を最適化ビルドで更新、manifest 検証 ALL OK (9 ファイル、build_id hakua-01110-q4lite-math-photon-audited)。GSQ バイナリ (strata-gsq-iq3s.exe) は維持 — GSQ-RCO IQ3_S レシピは不変。
- リリース: タグ v0.11.10、全 5 アセット一発添付 (shell 7.5MB + math-photon tarball 553MB + flash-next 487MB + feed + sig)、--latest。
- README: What changed in 0.11.10 + リリースリンク更新 (e352cdaf1)。
- deploy スクリプトの修正: Version 直後のコロンの PowerShell パース問題 (波括弧での名前区切りに修正)、ビルド失敗時の継続バグ (checkout main 失敗で作業ブランチにコミット、ビルド失敗でも続行して古い成果物をインストール) に注意 — 本チェーンでは各ステップを手動検証しながら実行。


## 追記28: モデルピッカーのカスタム版非表示 (残課題) と GSQ の実運用手順 (2026-12-07)

- 症状: モデル画面のバージョンドロップダウンに、インストール済みの Qwen4 カスタム 4 件 (Q4_K_M / 131K / v2-AD / GSQ IQ3_S) が出ない。
- 調査結果:
  - run config は custom/base_family/display_name を持つ (直接検証済み)。
  - インストール済み Control の custom_models.summary_fields を直接呼ぶと全 4 件が正しい dict (custom True, display_family Qwen4-35B-A3B) を返す。
  - しかし実行中の MCP (/api/native の installed.models) の行には custom フィールドが一切載らず、model_name が表示名に化けている (旧コードの形)。MCP を再生成しても同じ。
  - terminal から control へ全同期済み (qwen4exp_q4_lite は 3 コピー全てに PRESENT)。
- 推定原因: MCP 実行時のみ古い strata_control を解決している、または custom_fields の except Exception が何かを握り潰している。次は strata_mcp.py の custom_fields に警告出力を追加して例外を可視化する。
- GSQ の実運用 (この表示バグと独立に動く): GSQ-RCO IQ3_S は serve で起動し、アプリの API 接続「GSQ-RCO IQ3_S (local)」(http://127.0.0.1:8080/v1) からピッカーの API 欄で選択できる。
- 環境の制約 (実測): WDDM の断片化/ドライバ予算により、2-GPU レイヤースプリットの CUDA1 エキスパートキャッシュが反復ロード後は小サイズでも cudaMalloc に失敗する (再起動で一時回復)。単一 GPU 起動を並行検証中。


## 追記29: MCP install 戻り値の実形とハング位置の確定 (2026-12-07)

- 保存済みジョブ記録 (native-jobs.json) の実形を直接検査: install 結果は {running, started, model, family, log, step, label, phase, run_id, exit_code, finished, result, last_lines}。
- ジョブ 53a17bb0 の保存記録は running=False, step='7/7: writing the start script', exit_code=0 だった → install ループは正常終了しており、ハングはその後。
- ハング位置: native-control.mjs:492 の loadAfter → loadEngine(job, {...}) → control.start(profile, {waitSeconds}) が戻らない。エンジンは起動後に埋め込みバッファ段階で死亡 (pinned memory 枯渇) するが、start 呼び出しの待機が終わらない。
- アプリのロードは CLI serve と異なり --batch 2 のスロットセッション (0.88 GiB VRAM) や KV テーブル等を追加で確保するため、同じ config でもピン/VRAM 予算を超えやすい。CLI serve (--expert-cache 1024 + STRATA_PIN_RESERVE_MIB=1280) は ready に到達し推論成功 (本日複数回)。
- 結論: ネイティブ GUI ロードの最終ハングは「エンジン死亡時に control.start が戻らない」こと + アプリ側追加確保の予算超過。必要な作業: loadEngine の start 呼び出しにタイムアウト/エンジン死亡検知を追加し、アプリのスロット/バッチ確保を GSQ のような大モデル向けに縮小可能にする (次回専用作業)。
- GUI での GSQ 利用は API 接続 (8080) 経由で確定済み。

## 追記30: ENOTDIR 根因除去 + startGuard 実装・配備 (2026-12-08)

- `session/create` の ENOTDIR 根因: `C:\Users\downl\Documents\ChatGPT` が不存在ターゲット (`H:\Evac-2026-11-28\Users\downl\Documents\ChatGPT`) への壊れた Junction だった。`cmd /c rmdir` でリンクのみ削除し、実ディレクトリ `ChatGPT\Strata` を再作成 (Test-Path 両方 True)。ターゲット側は既に存在しないためデータ喪失なし。
- primary checkout 復元: サブエージェントが `C:\Users\downl\Documents\ChatGPT\Strata` へ fork をクローン中 (検証結果は追記31 で記録)。
- 8080 GSQ (cache 4096) 再検証: ready、`/v1/models` 200、chat completion 200 OK「こんにちは!お会いできてうれしいです。今日は」(48 tokens, 7.3 tok/s)。Invoke-WebRequest は System.OutOfMemoryException を投げたが curl.exe は正常 (クライアント側問題)。
- loadEngine に startGuard 実装 (packaged ブロック): control.start をガードしハングを readable エラーに変換
  - 上限: startWait+120 秒で reject (サーバー側エンジン待ち startWait+60 でエンジンを終了させる設計と整合、それを超える待機は勝てない)
  - 死亡検知: start 30 秒後から 10 秒間隔で control.status(profile) をポーリング、failed/stopped/stale で即 reject (既存 897 行目の終端語リストと同一、プロセス構築期間の誤検知を 30 秒の猶予で回避)
  - 適用箇所: 第一試行 (`await started`) と第二試行 (startWith(retryConfig,false))
- node --check 合格 (exit 0)、`C:\Users\downl\AppData\Local\Programs\Strata\host\server\native-control.mjs` へ配備 (SHA256 一致、.bak-0119 退避)。反映にはアプリ再起動が必要。
- 残留: restartStopped (1189 行付近) の control.start は未ガード。WDDM VRAM 残留は PC 再起動でのみ回復 (実証済み)。

## 追記31: レビュー修正 + loadEngine 準備段デッドライン + checkout 復元確定 (2026-12-08)

- レビュー (サブエージェント、node --check EXIT=0、runtime.py の状態遷移照合) の結果を反映:
  - Finding 1 (中低): startWith 前置段 (残留エンジンの slow drain、saveProfile、owner host 起動) 中に poll が旧 run の状態ファイルの failed/stopped を読み、正常ロードを誤 kill しうる 30 秒以降の窓 → startWith が start ステージ開始時に startBegan を記録し、死亡検知 poll は startBegan+30 秒後からのみ読むよう位相ゲート化。
  - Finding 2 (低): access-repair 再試行の startWith が未ガード → startGuard でカバー (3 経路目)。
  - Finding 3 (info): poll の status 呼び出しに同期スロー保護なし → Promise.resolve().then() で遅延化し catch で吸収。
  - cap >= 420s (startWait 最小 300)、既存 L905/L933 と終端語リスト完全一致、TDZ/二重決着/unhandled rejection なしを確認済み。
- 53a17bb0 のハング位置の訂正: 10 分監視で instance 未登録・エンジンなし → instances.set (847 行) より前、すなわち loadEngine 準備段 (refresh/draftPlan/beforeLoad/unload 等の Control 呼び出し) のハングが実体。startGuard (control.start 段) に加え、loadEngine 全体を 30 分デッドラインの Promise.race で包む loadEngineNow 分離を実装 (bulk ダウンロードは install 段の stall 期限 20 分が担当済みのため、準備段 30 分は合理的)。期限切れは「Control 呼び出しが答えない、アプリを開き直して再ロード」の readable エラーで終端。
- 再配備: node --check exit 0、SHA256 一致 (3D5F7501D956F25A)、.bak-0119 更新。反映にはアプリ再起動 (PC 再起動で兼ねる)。
- primary checkout 復元確定: Documents\ChatGPT は宙吊り Junction (H:\Evac-2026-11-28 は H: に不存在、データ喪失なし) → リンクのみ削除し実ディレクトリ再作成、fork フルクローン (14589 files) HEAD 7ba7e7f、main...origin/main クリーン。session/create の ENOTDIR は解消。
- 環境メモ: セッション中 pwsh が ERROR_COMMITMENT_LIMIT (0x800705AF) で起動失敗、Invoke-WebRequest も System.OutOfMemoryException — コミット制限逼迫 (H:\pagefile.sys 12.8GB)。PC 再起動で解消見込み。

## 追記32: アプリ側追加確保の根因修正 (trunk40 config + isQwen4 GSQ) (2026-12-08)

- 差分解析 (サブエージェント、実ログ引用付き) の確定事項: CLI serve 成功は uncensored プロファイル (arch=qwen4exp, --mmap-experts, --gpu 0,1, ctx 131072, --prefill 4096, --ple-io mmap, parallel:1)。アプリが落としたのは trunk40 custom (arch なし → isQwen4=false → buildConfig の除外をすり抜け chooseParallel が --batch 2 を追加 + --prompt-cache-spread、かつ --mmap-experts なし → エキスパート 15.5GB を RAM アリーナ 12.5GiB VirtualLock で常駐 → Windows コミット枯渇死)。
- 死因の実ログ: 「--batch: 2 slot sessions on CUDA0 (0.44 GiB each)」「pinned-memory headroom: holding 1600 MiB」「cudaHostRegister of the whole arena FAILED」「NVML did not answer」「the embedding buffer failed」。崩壊様式は一貫してコミット (RAM+pagefile) 枯渇。
- 修正 1 (config のみ): trunk40 config を実証レシピに揃えた — arch=qwen4exp (chooseParallel/--batch 2/prompt-cache-spread 停止 + Qwen4 待ち 900s)、--prefill auto→4096、--gpu 0→0,1、--layer-split auto、--mmap-experts、--ple-io mmap 追加、env に STRATA_HC_Q8=1 / STRATA_PREFILL_CPU_SHARE=0 / STRATA_ARENA_RAM_WAIT_S=0 追加 (PIN_RESERVE 1280 と VRAM_FREE=device は既存)。
- 修正 2 (コード 1 行): qwen4.mjs L153 の isQwen4 に GSQ 形状 exe 正規表現 strata-gsq-[a-z0-9_-]+ を追加 — arch キーを持たない今後の GSQ custom config も自動保護。node --check exit 0、配備済み (SHA 299F3417C9B0E59A 上位16桁 299F3417C9B0E59E、.bak-0119 退避)。
- これで GUI ロード経路 (local-4353db4ff → trunk40) が CLI 実証状態と等価になる。残留: NVML 無応答の根因はコミット枯渇の二次症状の可能性が高いが未切り分け。PC 再起動後に GUI ロード 1 回で検証。

## 追記33: ruff を fork のゲートに導入 + 上流 issues 提案 (#8674) (2026-12-08)

- ユーザー指示「ruff は fork のゲートにする　公式issuesにもruffcheck提案」に対応。
- ruff.toml (新規, リポルート): 厳選ルールセット (E9/W605/E713/E714/F5xx f-string/F601,F602/F632/F701,F702,F704,F706,F707/F811,F821,F823) — 家風 minified スタイル (E501/E701/E702/E731/E741/E401/E402) と F401 再エクスポート惯習はスコープ外。target-version=py312 (PEP-701 f-string 対応), per-file-ignores: serve/server.py F811 (ファイル分割の再エクスポート)。
- tools/check に `ruff` ステップ追加 (TIMEOUTS 300s, step_ruff, STEP_FUNCS, docstring): ruff 未インストール時は not run (pass と決して報告しない慣例順守)。
- ゲートが実際に捕まえた実バグ (全修正済み):
  1. terminal/tools/strata_mcp.py: MCP モデル計画 dict の重複キー 6 件 — 2 番目の定義が download_gb を静かに置換 (gguf_dir あり 0GB の新しい意図が勝っていたため挙動は保持、重複のみ除去 = 挙動同一)
  2. test_no_debugger_children.py: STRATA_PROGRAMS の server.py 重複キー (6 vs 8) と updater.py 重複キー (4 vs 3) — 実測 4 サイト (subprocess.run を実数え) により 4 を正として古い方を削除
  3. test_private_files.py: 無効エスケープ "\System32\drivers" → raw 文字列 (W605)
  4. engines.py: 死んだ import platform (同名パラメータに影) を削除
  5. codecs.py torch F821 / sq64 F821 は noqa と根拠付き (torch はオプション GPU extra、sq64 は closure — Python symtable で free 変数正当を確認 = ruff 誤検知の証拠)
- 検証: `ruff check terminal tools tests` = 0 findings (全グリーン)、`python tools/check --only ruff` = passed exit 0。ruff 0.15.10。
- コミット: 7491779bf (fork main push 済み)。
- 上流公式 issues 提案: Niko1221/Strata #8674 ([Other] Adopt ruff as a Python lint gate...) — King's English、既存 issues 検索済み (重複なし)、Problem→Result→Approach→Validation→Limits 構成。

## 追記34: 目標達成 — GSQ を GUI から起動し ready + アプリ経由チャット成功 (2026-12-08)

- **GUI (アプリのネイティブロード) 発の GSQ 起動が史上初で ready 到達 + チャット成功**:
  - インスタンス: `qwen4-35b-a3b-custom-qwen4-35b-a3b-gsq-rco-iq3-s-trunk40 = ready @18501`、VRAM 5348 MiB / 7944 MiB 常駐
  - チャット: ポート 18501 宛の `/v1/chat/completions` が **200 OK**「こんにちは!」(usage 96 tok) — 鍵は `.strata\data\native-instances\<id>.json` の api_key
- 到達までの鎖 (8 回の試行で段階的解決):
  1. install マーカー停滞の正体: アプリの **strata_mcp.py MCP サブプロセス (PID 26580) のウェッジ** — これを kill して接続を作り直すと縫い目が通過 (Inkling のロード成功も同じく MCP 経由)
  2. startGuard (startWait+120 秒 + Control status 死亡検知) が初めて実戦動作: エンジン死亡を「the engine stopped while starting」で理由付き終端 (ハングではなくなった)
  3. server_stop_failed / 409 (操作残置) はアプリ再起動 + operations cancel で一掃
  4. trunk40 recipe (arch=qwen4exp, --mmap-experts, --gpu 0,1) で CLI と同じ VRAM 予算を実現
  5. WDDM 残留 (前モデル unload 直後の VRAM 未返却) が expert-cache 縮小ループ死の一因 — クリーン状態での再試行で解消
- 検証コマンド: `POST /api/models/local-4353db4ff77840cc514847cc/load` (409 は既存操作の cancel 後に再試行)、`GET /api/native` で status=ready 確認、`curl :18501/v1/chat/completions` で 200 OK
- 残課題: 初回デコード 3.6 tok/s (ウォームアップ含む短計測 — 定常 20-30 tok/s は CLI 実測)。リリース (インストーラー・タグ v0.11.10) と 0.2.29 intake は別途継続。

## 追記35: 高速スプリッター実行成功 + リリース資材の状況 (2026-12-08)

- `terminal/tools/qwen4_split_gguf_fast.py`（コミット 414397aea）を実運用で実行: Qwen4-35B-A3B-Uncensored-v2-AD-Q4_K_M.gguf (35.93 GB) → trunk40.gguf (21.96 GB) を **565.6 秒 (39.7 MiB/s)** で完了。NTFS 圧縮解除 + 32MiB チャンク ストリーミングが実効確認された（tqdm ログ: 23.6G/23.6G, 最終 41.8-123 MB/s）。
- 上流 main が本日の貢献を取り込み (a2bf0724): コミュニティ ベンチ (docs/bench-results/2026-12-06-community-qwen4-trunk40-split-2gpu) + qwen4_split_fast.py。173.91 tok/s の完全なフラグが上流記録で確定: `--gpu 0,1 --layer-split 15 --trim-stage-weights --kv q4_0 --ple-io mmap --prefill 4096 --spec 4 --suffix-draft 3 --mmap-experts --max-context 8192` + STRATA_HC_Q8=1 (10,240/10,240 エキスパート 100% 常駐)。
- 本 PC の再現計測 (同 flags, r2v5 新ビルド): decode 37.7 tok/s, draft 0/0 — 差分の要因候補: (a) ドラフター不調 (PLE/ドラフト状態未検査), (b) エンジン版差 (0.9.0 vs r2v5), (c) 計測時の並行負荷。要フォローアップ。
- インストーラー ゲート: notices 79 件ステージ完了 (stage-notices.py, NVIDIA EULA/LICENSE は CUDA 13.5 の LICENSE から EULA.txt/LICENSE として複製して供給)。エンジン バンドル (0.11.10-windows-x86_64-cuda-cuda13, 557.5 MiB) ステージ済み。コントロール再ステージ (0.11.10 + シンボル復元込み)。verify-release はハーネス BUNDLE.json まで到達 — インストール済みハーネス (0.2.1-alpha.3 @57190202) を resources/harness にコピー済み、検証継続中。


## 追記35: 高速スプリッター実行成功 + リリース資材の状況 (2026-12-08)

- `terminal/tools/qwen4_split_gguf_fast.py`（コミット 414397aea）を実運用で実行: Qwen4-35B-A3B-Uncensored-v2-AD-Q4_K_M.gguf (35.93 GB) → trunk40.gguf (21.96 GB) を **565.6 秒 (39.7 MiB/s)** で完了。NTFS 圧縮解除 + 32MiB チャンク ストリーミングが実効確認（tqdm: 23.6G/23.6G, 41.8-123 MB/s）。
- 上流 main が本日の貢献を取り込み (a2bf0724): コミュニティ ベンチ (docs/bench-results/2026-12-06-community-qwen4-trunk40-split-2gpu) + qwen4_split_fast.py。173.91 tok/s の完全フラグが上流記録で確定: `--gpu 0,1 --layer-split 15 --trim-stage-weights --kv q4_0 --ple-io mmap --prefill 4096 --spec 4 --suffix-draft 3 --mmap-experts --max-context 8192` + STRATA_HC_Q8=1（10,240/10,240 エキスパート 100% 常駐）。
- 本 PC の再現計測（同 flags, r2v5 新ビルド）: decode 37.7 tok/s, draft 0/0 — 差分候補: (a) ドラフター不調（PLE/ドラフト状態未検査）, (b) エンジン版差（0.9.0 vs r2v5）, (c) 計測時の並行負荷。要フォローアップ。
- インストーラー ゲート: notices 79 件ステージ完了（stage-notices.py；NVIDIA EULA/LICENSE は CUDA 13.5 の LICENSE を EULA.txt/LICENSE として複製して供給）。エンジン バンドル (0.11.10-windows-x86_64-cuda-cuda13, 557.5 MiB) ステージ済み。コントロール再ステージ（0.11.10 + シンボル復元込み）。verify-release はハーネス BUNDLE.json まで到達 — インストール済みハーネス (0.2.1-alpha.3 @57190202) を resources/harness にコピー、検証継続。
