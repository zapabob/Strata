# Strata 0.21.0 候補の記憶と接続設定

## 要求と判断
- MEM-01 新ハーネスでも SOUL.md、MEMORY.md と Hakua 記憶機能を利用する。ローカルの管理文書と認証された記憶セッションは区別する。
- CMP-01 既定の自動要約と 20% 目標が残っていることを実行で確認する。
- KEY-01 Windows のクラウド接続キーをユーザー環境変数に移し、接続 JSON に値を残さない。ローカル推論サーバーの認証設定には触れない。
- PC の CLAUDE-FABLE-5.md は正本が存在しなかった。AGENTS、MILSPECLLMOps、実装開始ゲートと Security SOP を適用。本人の会話、記憶、キーをテストには使っていない。

## 変更
- app/host/server/agent/llm-shape.mjs と local-chat-documents.mjs でローカルの補助エージェントにも管理文書を反映する。通常のサンプリング設定は変更せず、文書がなければ元のリクエストを維持する。
- index.mjs、native-hakua-chat.mjs、llama-memory.mjs、src/components/HakuaLlamaChat.tsx でデスクトップ所有のローカルプロファイルとターンごとの読み取り同意を確認し、上限内で資料を追加する。質問、保存許可、独立したワークスペース許可を維持する。ユーザーの記憶 DB を全エージェントに公開しない。
- server/provider-environment.mjs、model-providers.mjs、atomic-file.mjs、native-control.mjs でユーザー環境変数を接続先、プロトコル、ID、データディレクトリに対応付ける。PowerShell への値の受け渡しには標準入力を使い、読み戻してから JSON を置換する。旧変数の削除はファイル置換後。環境変数が読めなければ対象接続を認証なしで使わない。モニターも同じ接続情報を使う。文書は app/host/docs/design-system-notes.md と terminal/serve/MEMORY_HARNESS.md を更新。
- app/host/tests の local-chat-documents、native-hakua-chat、llama-memory、memory-documents、model-providers、provider-environment に試験を追加・調整。Windows で子プロセスの終了前に一時領域を消さないよう修正し、合成 SQLite 記録の承認元を指定。承認チェックの緩和はしていない。

## 検証
- app/host で同梱 Node 24.24.0 の scripts/test.mjs を使用。C:/Dev/inc248/memory4.log は STRATA_TEST_CONCURRENCY=1、Strata Harness 0.4.0 の同一ピンの既存バンドルで 79 合格、2 スキップ。Windows の POSIX モードおよびファイルシンボリックリンク権限に関する試験。並列時に発生した起動失敗 2 件とタイムアウト 2 件は直列で再現せず。
- tests/agent-compaction.test.mjs は実ハーネスと合成推論サーバーで 3/3 合格。既定、20% 目標ともに要約後継続を確認。C:/Dev/inc248/compact-live.log。
- tests/model-providers.test.mjs、provider-environment.test.mjs、agent-compaction-settings.test.mjs、agent-compaction-threshold.test.mjs、plain-compaction.test.mjs、agent-compaction-limit.test.mjs は 38/38 合格。C:/Dev/inc248/providers2.log。
- Windows の一時プロファイルで合成キーを保存、再オープン、実ユーザー環境変数から取得、JSON に値がないことを確認、削除と不在を確認。既定プロファイルに model-providers.json は存在せず、実データ移行はなし。
- terminal で python -X utf8 -m unittest serve.test_memory_harness serve.test_llama_memory は 49 合格、2 スキップ。C:/Dev/inc248/hakua-python.log。

## 残留リスクと次の確認
環境変数は暗号化されず、他のプロセスが継承し得る。Host は起動時に管理変数を自身のプロセス環境から外す。外部での変数変更は Host 再起動で反映する。プロファイルの移動時は再入力が必要。移行失敗時は元の JSON が平文を保持し得る。過去のバックアップは変更しない。突然終了時には旧変数が残る可能性がある。Windows 以外は従来の保存方式。実クラウドへの通信、実モデルによる要約品質、インストール後の確認はこの試験の範囲外。別途進行中の Q4 ビルドで native_mmvq.cu の ptxas が 0xC0000005 で停止したため、配布前にはビルドの結果確認と検証が必要。

## Final checks

npm.cmd run typecheck (C:/Dev/inc248/type-memory.log) and git diff --check exited 0.
