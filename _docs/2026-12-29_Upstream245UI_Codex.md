# 2026-12-29 Hakua UI と Strata v0.2.45 の統合

## 概要・要求

担当は Codex の UI 作業。公式の新しい UI、操作と API を保持し、Hakua の機能が同等の公式導線に合流できる場合はその導線に統合する。担当範囲は `app/host/src/**`、`app/host/index.html`、`app/host/vite.config.ts` と本記録に限定した。Server、既存の試験コード、依存ツリー、実行エンジン、ビルド、導入と公開は別担当。

| 基準 | Git オブジェクト |
| --- | --- |
| 共通祖先 | `464a7bde8c67caf98a65a971fa8bc9856720941c` |
| Hakua | `e04a10c5190bb299fb32469c019fef1a5d434f95` |
| Strata v0.2.45 | `233fe3b3d56092434d36943ce7128b102cda3534` |

## 開始条件と判断

- PC の `AGENTS.md`、`.codex/AGENTS.md`、`milspec-codex-standard`、共通総則、開始ゲート、スキル選定、Security、WebApp / Application Development、Frontend Design、TypeScript の各 SOP、プロジェクトの `AGENTS.md`、README、セキュリティ文書、既存の設計・操作規約と実装ログを参照した。
- 正本 `C:/Users/downl/_docs/prompts/CLAUDE-FABLE-5.md` が存在しないため親担当の記録を確認し、PC 共通・プロジェクトの厳しい基準を継続適用した。ダウンロード用コピーを代用していない。追加指定の `frontend-ui-engineering` と `agent-self-review-evolution` は該当資料がなく、既存 UI と SOP に基づく照合・自己レビューを実施した。
- 今回はローカルにある三つのリビジョンと対応するサーバー実装の照合を担当した。新規の外部調査、依存追加、個人データの転送、GPU 実行、実機の設定操作、公開操作は行っていない。RAM の一過性誤読の報告を踏まえ、履歴から取り出したファイルは Git ブロブのハッシュを照合し、書き込み後にも再読した。
- UI は公式の画面遷移、フォーカス・下書き・世代管理と権限確認を前提に、同等機能がある箇所に独自の選択肢を組み込んだ。旧画面全体を復活させて新旧 API を並走させる方法は採用しなかった。

## 実装と確認項目

| 要求 | 主な変更対象と実装 | 試験観点 |
| --- | --- | --- |
| UI-01 起動と再接続 | `index.html`、`vite.config.ts`、`main.tsx`、`app/App.tsx`、`lib/client.ts`、`lib/host-token.ts`、`lib/store.ts`。Host/Shell の版不一致検知と同一オリジンのトークン更新を維持。手動の再試行で古い HTTP 応答・購読通知を無効化し、同時マウントを一つにまとめる。生成中の通信は保護し、接続の成功はイベント側で判断。 | build-identity、bootstrap-hang-0213、bootstrap-ownership、client-recovery、event-stream-ownership |
| UI-02 モデル、リソース、取り込み | `screens/ModelRun.tsx`、`components/NativeModels.tsx`、`NativeLocalModel.tsx`、`ModelImportCheck.tsx`、`NativeSettings.tsx`、`UseModelFiles.tsx`、`lib/native-catalog.ts` など。公式カタログ、ローカルモデル、HF・Muse Q4D4、常駐操作、Julietta を含む既存モデル別設定、BasinKV・PrismML・TurboQuant、GPU の役割・分割、制御用プロファイルを統合。リンク取り込みは確認と再検査を経由。Qwen3.6 など対象外へ通常の KV 既定値を送らず、不明な保存形式の選び直しに対応。 | gpu-roles、run-selection、kv-choice-family、inkling-lineup、glimmer-catalog、local-shape-import、muse-selection |
| UI-03 チャットと履歴 | `screens/Chat.tsx`、`app/Sidebar.tsx`、`components/ChatModelPicker.tsx`、`ComposerControls.tsx`、`TelemetryPopover.tsx`、`lib/chat-metrics.ts`、`lib/store.ts`。公式のキュー・ドラフト・写真添付・記事参照・ゴミ箱と、サイド質問・検索・カメラ・読み上げ・作業場所間の移動・選択削除・設定依存のアーカイブ整理を統合。選択 API を替えた時に前の回答の消費量を混ぜない。 | draft-files、chat-shell、reply-performance、move-chat-workspace、chat-stream-terminal、ux-web-search |
| UI-04 設定・作業 | `screens/Settings.tsx`、`screens/Skills.tsx`、`components/SettingsTools.tsx`、`SettingsUpdates.tsx`、`MemoryDocuments.tsx`、`app/TaskTree.tsx`。公式の設定ドラフト・メモリの確認を残し、文書、エージェントメモリ、RustXNG、スキルのオンデマンド利用、単一ファイルとフォルダの取込、ワークフロー、ワークスペースとタスク操作に対応。更新ページリンクに `noopener noreferrer` を指定。 | memory-documents-ui、ux-skill-import、session-workspace、workspace-new-chat |
| UI-05 監視と互換 | `screens/Monitor.tsx`、`lib/native-monitor.ts`、`lib/no-model.ts`、`app/Sidebar.tsx`。GPU 番号は 0 始まり。古い測定値、未取得、読み込み解除、通信不能を区別。旧 `components/NativeMonitor.tsx` と `screens/Tuning.tsx` は上流の統合に合わせて削除し、GPU 番号表示とコンテキスト上限処理を統合先へ移した。 | native-monitor-projection、monitor-activity、engine-tab-shapes、native-models-context |
| UI-06 翻訳 | `locales/*.json` と `lib/i18n.ts`。同じ ID で文言が異なる `et51` から `et68` までの独自側を `hakua_et*` に分けた。設定の読込エラー、不明な KV 形式、タスク未登録の文言を追加。 | locale-key-collision、locale-gaps、languages-and-catalog、全カタログのキー照合 |

全ファイルの範囲は次の Git コマンドで再現できる。対象名は上記に挙げたものを含み、ロケール別 JSON と独自専用コンポーネントも含む。

```powershell
git diff --cached --name-status 233fe3b3d -- app/host/src app/host/index.html app/host/vite.config.ts
git ls-files -u -- app/host/src app/host/index.html app/host/vite.config.ts
git -c core.whitespace=cr-at-eol diff --cached --check 233fe3b3d -- app/host/src app/host/index.html app/host/vite.config.ts
```

## 検証コマンド

```powershell
Set-Location C:/Dev/u20/app/host
$node = 'C:/Dev/p018/app/desktop/src-tauri/resources/node/node.exe'
$env:GOMAXPROCS = '1'
& $node node_modules/typescript/bin/tsc --noEmit --pretty false
$names = @(
    'build-identity',
    'locale-key-collision',
    'image-selection-ownership',
    'muse-selection',
    'muse-sidebar-chip',
    'native-monitor-projection',
    'run-selection',
    'session-workspace',
    'native-models-context',
    'context-ui',
    'move-chat-workspace',
    'ux-web-search',
    'composer-draft',
    'deepseek-speed',
    'draft-files',
    'draft-index',
    'glimmer-catalog',
    'gpu-roles',
    'memory-documents-ui',
    'model-library',
    'model-picker',
    'ux-skill-import',
    'version-picker',
    'monitor-activity',
    'native-two-models',
    'slash-commands',
    'locale-gaps',
    'kv-choice-family',
    'chat-shell',
    'reply-performance',
    'languages-and-catalog',
    'inkling-lineup',
    'first-chat-model',
    'new-chat-model',
    'native-models-meta',
    'native-models',
    'muse-chat',
    'local-shape-import',
    'local-model-files',
    'bootstrap-hang-0213',
    'bootstrap-ownership',
    'chat-stream-terminal',
    'event-stream-ownership',
    'client-recovery',
    'native-settings-response',
    'store-stability',
    'engine-tab-shapes',
    'drafting-kept',
    'workspace-new-chat'
)
$tests = $names | ForEach-Object { "tests/$_.test.mjs" }
& $node --test --test-concurrency=1 --test-reporter=tap --test-timeout=45000 @tests
```

## 実測・切り分け

- 初回の型検査と選抜24スイート120件を確認後、追加の48スイートで242件中208件通過、34件失敗。手動再接続時の世代、古い購読の解放、重複したモデル表示の判定、翻訳未登録、保存 KV の不明値と API 選択の処理を修正した。サーバーや画面のモック不足と旧ソース文字列への依存は Host 試験担当へ共有した。
- 再接続の修正直後の `bootstrap-hang-0213` では同時に二度の読み込みが走り、重複禁止のテストが失敗した。失敗したテストの待機が残ったため、その試験の子プロセスだけをコマンド、親 PID、起動時刻で確認して停止した。同時マウントの共有を復元後、同スイートは22件中22件通過。
- 追加9スイートは63件中62件通過、スキップ1件。別途、全10言語、各23カタログで全7,498 ID の一致と JSON 内・カタログ間の重複なしを確認。差し込み番号の差は英語の複数形の接尾辞 `s2463` の `{1}` だけで、英語以外は個別の文法を使う。
- 最終ソースで `tsc --noEmit --pretty false` を実行し、診断0件、終了コード0。途中で判明した KV 省略時の型不一致は、ロード判定用の値と送信する設定の有無を分離して修正した。
- 最終の選抜49スイートは Node.js 24.22.3 の TAP で総数290、通過289、失敗0、中断0、スキップ1、実行時間137304.0148 ms、終了コード0。スキップは `outside file symlinks are rejected` で、Windows のシンボリックリンク作成権限不足。テスト出力は端末で確認し、再現コマンドと集計を本記録に残した。
- `git ls-files -u` は担当範囲で0件。版 `233fe3b3d` との差は246ファイルで `git diff --cached --check` は0件。Hakua 側 HEAD 基準では上流追加の `components/DraftAttachments.tsx` 末尾の空行1件を検出した。上流と一致するブロブ `c04f4592cc68` を維持した。
- 本記録を除く担当ソース715件の作業ツリーを Git インデックスと再読照合し、二度とも全件がバイト単位で一致。`git ls-files --stage -z -- app/host/src app/host/index.html app/host/vite.config.ts` の標準出力の SHA-256 は `ef41d34a1cdc0f5c3e2c568fc1a67ce298c92dff608f2e7da075f416481c00a3`。誤読の可能性を排除するハードウェア診断は実施していない。

## 自己レビュー・残留リスク・次の確認

- 同一機能を複数回調整し、拡張試験で不一致が出たことと担当単位の完了を契機に、タイムアウト、古い応答、モデルの同一性、翻訳キー、状態表示を再確認した。タイムアウトを長くして再試行を抑止する方法や、読み込み解除を単純な待機扱いにする方法を避け、起動と購読の有効範囲および実際のモデル状態を判定する実装を採った。共通ルール・SOP・スキルの変更は行っていない。
- 上記は UI 単体および選抜した連携経路の確認。初期の失敗のうち、旧試験モック、その他のサーバー試験や選抜外の表示については Host 担当の結果と突き合わせる必要がある。デスクトップ本体、全画面の実ブラウザ、実 GGUF／HF の取り込み、GPU の割り当て・帯域・精度、配布用ビルドは本担当では未検証。
- 親担当の統合試験で現在の Shell と Host の起動、再接続、プレビュー後のインストール確認、モデル切り替え、カメラ・音声権限、狭幅・日本語・RTL の表示を確認する。却下された Muse-Glimmer の2層ループは再開していない。

## 追記 2026-12-30　Windows 手動配布のカード描画プログラム

UI-07 は公式のベンチマーク画像の保存を Windows 手動配布でも使えるようにするための配布前検査。追加割当は `tools/release/manual_windows_gate.py` と `tools/release/test_manual_windows_gate.py`、本記録の追記。Python SOP と `pyproject.toml`、`ruff.toml`、既存の配布検査・テストを確認した。正本プロンプトは引き続き欠落し、前述の厳しい基準を適用した。

### 原因と修正

公式の Tauri 資材に `resources/cards` が追加され、手動配布側の厳密な対応表が古いまま残っていた。実際の `tauri.conf.json` と対応表を比較するテストを追加し、不一致を再現した。検査では `resources/cards` を `cards` に対応付け、配布元とポータブル ZIP の双方で `cards/strata-cards.exe` を必須にした。既存の配布元・導入済みツリーのバイト照合、受領記録、署名なし手動版と更新系の区分、追加資材と CLI の検査を保持した。

カード描画プログラムは単独の Rust 製品で、アプリ本体と版が異なる。アプリの版番号は強制せず、ZIP メンバーのサイズに基づいて範囲を確認し、DOS ヘッダー、PE 署名、AMD64、PE32+ を検査する。配布時の SHA-256 固定と通知文の準備は親担当の範囲。既存の検査を無効化したり、配布物を実行して例外扱いにする方法は採用していない。

### 再現と結果

```powershell
Set-Location C:/Dev/u20
$uv = 'C:/Users/downl/.local/bin/uv.exe'
$venv = 'C:/Dev/kv-proof-tools/reuse/v018/pytest-018/Scripts'
$run = @('run','--offline','--no-project','--python',"$venv/python.exe",'--no-python-downloads')
$env:PYTHONDONTWRITEBYTECODE = '1'
$env:PYTEST_DISABLE_PLUGIN_AUTOLOAD = '1'
$env:RAYON_NUM_THREADS = '1'
& $uv @run python -B -X utf8 -m pytest -q -p no:cacheprovider --tb=short tools/release/test_manual_windows_gate.py -rs
& $uv @run "$venv/ruff.exe" check --no-cache tools/release/manual_windows_gate.py tools/release/test_manual_windows_gate.py
git diff --cached --check HEAD -- tools/release/manual_windows_gate.py tools/release/test_manual_windows_gate.py
```

- 実装前に新規条件を選抜し、対応表の不一致、双方から欠落した場合の見逃し、更新したチェックサムで破損を覆い隠せる初期条件を再現した。欠落・破損時に後段の別のエラーだけが発生する状態も不合格としている。
- Python 3.12.10、pytest 9.1.1 で最終41件通過、サブテスト80件通過、1件スキップ、失敗0、4.60秒。スキップは Windows のディレクトリシンボリックリンク作成権限不足による WinError 1314。Ruff 0.15.22 のリポジトリ設定で両ファイルに指摘なし。選択した環境に Black と Flake8 はなく、依存を追加していない。
- 自己レビューで、実環境との対応表比較に加え、導入済みファイルとの不一致、欠落、ヘッダーの切り詰め、領域外オフセット、32ビット版への取り替えの回帰試験を確認した。実施したのは無害な模擬資材による試験であり、実配布物の出荷判定・描画・インストール試験は含まない。次の確認は親担当による実バイナリの固定、両スタイルの描画と配布物全体の照合。
