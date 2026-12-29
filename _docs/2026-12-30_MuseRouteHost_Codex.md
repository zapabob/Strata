# Muse の Host 起動経路と手動更新表示

## 背景と開始条件

- HOST-65-1。統合時に研究用 Muse と画像用 Glimmer の引数を分離し、明示的な矛盾を起動前に拒否する。無効にした画像、DFlash や保存済み設定を勝手に変更しない。Q4D4、QSA、Julietta は適用可能な経路で維持する。
- HOST-65-2。署名なし手動配布ではウィンドウ操作と自動更新を分け、更新可能という誤表示を避ける。
- 2026-12-30 JST。再起動後の作業ツリーは `e04a10c5` と `233fe3b3` の統合中。HOME と Codex の AGENTS、共通SOP、実装開始ゲート、Skill Selection、DeepResearch、Security、LLMOps、WebApp と Application Development、TypeScript の順に適用した。deepresearch-defense-standard、milspec-codex-standard、hakua-strata-upstream を使用。判断はローカルの起動契約と既存コード・試験に基づく。
- 親記録 `2026-12-29_UpstreamIntegration_Codex.md` にある通り、正本 CLAUDE-FABLE-5.md と自己レビュー Skill が指定場所にない。PC標準の指示に従って欠落を記録し、厳格な AGENTS と SOP と手動自己レビューを適用。プロジェクト AGENTS、README、開発・セキュリティ資料、既存ログと C++ の `engine/include/strata/muse/dispatch.hpp`、Control と Host を参照した。依存変更、OS操作、GPU試験を行わず、試験は一つずつ別のプロファイルで実施する。

## 原因と変更範囲

- HOST-65-1。Host は同じモデルファミリーの研究用と画像用を区別せず、研究用にも画像用の並列数と補助モデルの設定を渡していた。`app/host/server/glimmer.mjs` で起動引数と専用実行ファイルから経路を判定し、`native-companions.mjs`、`native-control.mjs`、`native-serving-policy.mjs` で保存・起動・画像準備時に適用した。研究経路でも既存のファミリー識別は残した。汎用 Qwen の並列数や drafter を自動設定させないためである。
- `--gpus 2` 単独は従来の画像用 GPU 枚数として扱える。カンマ区切りや PCI アドレスは研究用を選ぶ。保存値 `parallel=1`、lookahead の off、手元にあるだけの補助ファイルは引数を生成しない。明示した画像用引数、画像専用 exe、DFlash の有効化、複数スロット、手動上書きによる経路変更は拒否する。起動用コピーで休止中のパスを外し、元の設定ファイルに残す。
- HOST-65-2。`app-ui.mjs` の状態表示を updater の有無と揃えた。手動配布ではカスタムウィンドウの操作を維持し、自動更新を利用不可とする。
- HOST-65-3。既存の DeepSeek GGUF のテストが失敗した。DSpark の無効化まで Qwen の制御と解釈し、Host で専用 shape の参照も拒否していた。`native-serving-policy.mjs` で arch が deepseek41、正しい `--model` の GGUF が 1 件、`--pack` なしの場合だけ、真偽値の mtp と auto/off の drafting を許可した。`deepseek-runtime.mjs` と `native-control.mjs` では、準備済みでエンジン欠落・不正の報告がない該当モデルに限り `component:strata-dsv41` を保持する。起動時の完全検証は既存の Serve と `engine_component.expand` に委ね、互換性の表示は unverified を維持した。任意の実行ファイルの探索や環境変数の追加はしていない。
- `app/host/tests/` の `native-companions.test.mjs`、`app-ui.test.mjs`、`native-serving-policy.test.mjs`、`deepseek-runtime.test.mjs` に回帰試験を追加した。

## 検証と自己レビュー

- 再現ログはローカルの `C:/Dev/vfc19/recover64/`。最初の `host65-red.log` は 17/22 件、`host65-green-a.log` は 52/53 件、DeepSeek の修正後の `host65-green-b.log` は 76/76 件通過。追加の競合拒否試験は `host65-route-guard-red.log` が 9/11 件、修正後の `host65-route-guard-green.log` が 19/19 件、`host65-route-final.log` が 73/73 件通過。試験群は重複する。
- 最終試験は Windows 上の Node 24.22.3 と既存のオフライン harness を使用。GPU を非表示にしてワーカーは 1 つ。以下は `app/host` での実行内容。Node 実行ファイルの SHA-256 は `86fc4785327db5f5c7558dc6156c543b433c313e813a222e088086222ab4afa6`。

```powershell
$env:CUDA_VISIBLE_DEVICES = $env:HIP_VISIBLE_DEVICES = $env:ROCR_VISIBLE_DEVICES = "-1"
$env:STRATA_TEST_CONCURRENCY = "1"
$env:STRATA_TEST_TIMEOUT_MS = "120000"
$env:STRATA_REQUIRE_HARNESS = "1"
$env:STRATA_HARNESS_DIR = "C:/Dev/vfc19/upstream52/hs61"
node scripts/test.mjs --test-reporter=tap tests/native-companions.test.mjs tests/glimmer-catalog.test.mjs tests/dsv41-catalog.test.mjs tests/native-serving-policy.test.mjs tests/deepseek-runtime.test.mjs tests/dedicated-runtime-guard.test.mjs tests/draft-layer.test.mjs tests/app-ui.test.mjs
```

- `host65-release.log` は 8 ファイルの 84/84 件通過。失敗、取消、スキップは各 0 件。SHA-256 は `e86483772ed502c4141f55b0031cbf7998508e2d89fe4c9b12177e01beade61f`。
- `dispatch.hpp`、`terminal/strata_control/engine_component.py` と Host の専用フラグを抽出して比較し、研究 25 個、画像 18 個の集合の一致を確認した。特別扱いする `--gpus` は別に値別のテストを行った。これは名前の集合の比較であり、すべての引数の構文の同一性までは保証しない。
- `git --no-optional-locks diff --check -- app/host/server app/host/tests` を通過。変更した 10 ファイルは書き込み後の再読で内容が一致し、`Get-FileHash` と `Flush($true)` 前後の SHA-256 も一致した。RAM の安定性を証明する検査ではない。
- 手動レビューの契機は上記の失敗と担当作業の完了。既存テストの緩和、全モデルへの専用エンジン例外、保存ファイル自体からの補助パス削除は避けた。局所の回帰試験で再発を検出できるため PC 共通基準の変更は不要と判断した。

## 残る確認

この試験群は Host 側の設定と起動要求およびローカル通信を検証する。実モデルを用いた推論、実 GPU、配布ファイルの展開、署名、Playwright E2E や公開作業は担当外。統合側で Host 全体の試験と配布構成での起動確認を行う。
