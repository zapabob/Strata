# Hakua Host の Strata v0.2.45 統合

## 概要と要求

- HOST-245-01　上流のチャット、Host 認証、禁止フォルダ、Harness、Skills、ダウンロード確認、更新確認を採用し、既存設定と独自機能を同じ API で扱う。
- HOST-245-02　native-only、BasinKV、GPU 0 起点、Q38 Dense、Q36、Muse 統合画像、Q4D4、HF、Julietta の経路を維持する。却下された Muse 2 層ループは再開しない。
- HOST-245-03　未署名の手動配布ではアプリと Control の更新適用を拒否する。署名済みの従来経路は出所・署名・レビューを維持する。
- HOST-245-04　公式と独自の両方の試験を維持し、同じファイルへの並行書き込み、選択変更、承認の失効、キャンセルを検証する。

## 前提と判断

共通祖先 `464a7bde8`、独自側 `e04a10c5190bb299fb32469c019fef1a5d434f95`、上流 `233fe3b3d56092434d36943ce7128b102cda3534` の進行中の 3 方向マージを引き継いだ。担当の競合は 93 ファイル。Host の対象ディレクトリと本記録だけを明示的にステージする。コミット、公開、上書きインストール、GPU 使用、実モデル起動、依存関係の導入は本担当の範囲外。

PC の両 AGENTS、MILSPECLLMOps と DeepResearch の Codex ミラー、共通総則、Implementation Start Gate、Skill Selection、DeepResearch、Security、LLMOps、WebApp、Frontend、Application、Internet、TypeScript、Python の該当規則、プロジェクト AGENTS、README、セキュリティ文書、設計と過去の統合記録を確認。正本 `CLAUDE-FABLE-5.md` の欠落は統合担当の記録と照合した。代替コピーは用いず、AGENTS と SOP の厳しい条件下で継続。基準は受領したローカル Git オブジェクト。外部の脆弱性情報、最新バージョンの再調査や新規の安全認証は本担当で行っていない。

## 変更対象と実装

- `app/host/server/index.mjs`、`app/host/server/agent/**`、`skill-*.mjs`、`chat-store.mjs`、`store.mjs`。公式のリクエスト保護とイベント、ストリーム、履歴保存、権限、フォルダ禁止、スキルの承認・公開・再編集を基礎に、同一生成元での再接続、ビルド識別、チャット補助、/btw、調査、Rustxng、学習設定、スキル遅延読込、コンテキスト調整を統合。自動の未承認メモリ書込みは再導入しない。SKILL.md 本文とフォルダは共有プレビュー API で識別し、混在を拒否する。フォルダは確認時のトークンと差分を検証し、本文はローカルの確認を要求する。
- `app/host/server/native-control.mjs`、`native-settings.mjs`、`control-runtime.mjs`、`engine*.mjs`、`model-*.mjs`、`hardware.mjs`、`supervisor.mjs` ほか。公式の計画、検証、起動、復旧、再接続に独自モデルの設定を接続。Q38 Dense は承認したパス・ファイル・設定を登録前に再検査し、表示名を Control へ渡し、検証済み SHA-256 を既存の再接続用形式で保存する。設定が起動待ちの間に変更された時は新しい明示引数を優先する。インストール済み一覧のタイムアウトは公式の 120 秒の後、`control_timeout` に限り 180 秒で再試行。停止・出力・初期化の旧 API を、公式のモデル切替制御と supervisor に接続した。
- `app/host/server/distribution.mjs`、`app-ui.mjs`、`updates.mjs`、`update-review.mjs`。手動配布プロファイルおよび旧 packaged native-only では、シェルのアップデーターを公開せずアプリ適用のレビューを発行しない。HTTP の予約、実行、内部ジョブ受付でも拒否する。署名済みエンジン更新は独立して従来の確認が必要。手動リリース URL は fork の固定リポジトリに限定。
- `app/host/scripts/test.mjs`、`app/host/tests/**`。実行環境の分離、公式 API と事前確認、オフラインの Host とブラウザ模擬環境、公式の GPU 照会と独自の読み取り専用プリセット照会を共存させた。

## 実行コマンドと証跡

リポジトリルートで `git show HEAD:<path>`、`git show 464a7bde8:<path>`、`git show MERGE_HEAD:<path>`、`git diff --name-only --diff-filter=U -- app/host/server app/host/tests app/host/scripts/test.mjs`、`git diff --cached --check` の対象限定版を使用した。Node 24.22.3 は同一 PC の同梱バイナリ `C:/Dev/p018/app/desktop/src-tauri/resources/node/node.exe` を用いた。各試験は `app/host` で `STRATA_TEST_CONCURRENCY=1`、`node scripts/test.mjs --test-reporter=spec tests/<名称>.test.mjs ...` の形式で実行した。

