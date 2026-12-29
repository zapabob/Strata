# 0.20.0 統合版と異常終了後の復旧

## 要求と境界

R1 は配布用コードと記録の復旧、R2 は既存設定・音声・画像・研究経路を保った GUI、CLI、統合エンジンの上書き導入、R3 は 8 言語の README、main 反映、タグ付き公開。前日の UpstreamIntegration 記録、各担当記録と併読する。PC の再起動、OS 設定変更、メモリ負荷試験を行わない。GitHub Actions は直前の dispatch が HTTP 422 で無効。権限設定は変更しない。既存承認の範囲内で低負荷で作業する。

## R1 破損と回復の検証

- 2026-12-30 00:09 JST のイベント 41 は BugcheckCode=0、ダンプ初期化に関するイベントもあった。前日の 21:54 と 22:28 に 0x1A の第1引数 0x41792 があった。Microsoft の [0x1A 説明](https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-0x1a--memory-management) と [イベント41の解釈](https://learn.microsoft.com/en-us/troubleshoot/windows-client/performance/event-id-41-restart) を参照。ページテーブルエントリー破損の検出であり、今回の停止原因と故障部位は未確定。RAM の修復は主張しない。
- 分離作業ツリーの索引 2351311 バイト、属性ファイル 3118 バイト、一時記録 23885 バイトがゼロ埋め。正常な開発元、未コミットの研究内容と現用アプリは変更していない。破損索引をバックアップ。通常読取と FILE_FLAG_NO_BUFFERING で確認。以前の modelstate.py と PDB は復元後の基準と今回の再読が一致。
- C:/Dev/vfc19/recover64 に証跡を保存。system-evidence.json、interrupted-files.json、recent-objects.json、protected/、candidate-index.json、restored.json、verified-index.json、verified-attrs.json を参照。別索引で git read-tree a2fdf838ff6283a8b140f3ab77684b568c7ce405 を行い、直近の46 blobを展開とオブジェクトIDで検証。.gitattributes は 48c2bd2f57e8ddc64cd4f39a5aaa6512ff63bad3 が既知の前状態と追記そのものと一致。52パスを照合し、ツリー e17165c46b73318c848d5314759e0f8ccb77d7c5 を再構成。旧索引の同一性確認後に原子的に置換。両親、18541項目、競合0、作業差分0、未登録2ログを検査。作業用の delta63.json は情報源に使わず検体を残した。
- 同梱 Harness のコピー中断で 23451 ファイル中 7520 ファイルのみ作成、うち796ファイルは全ゼロ。scratch-corruption.json と scratch-before.zip を退避して基準ファイルから置換、796件のハッシュ一致を確認した。途中のテスト、コンパイル、配布物を再利用して合格にはしない。

## QA 自己レビュー

再起動、ビット差、試験失敗を契機として開始時の保全対象に索引とステージ内容の識別を追加した。PC 共通指示や検証条件を緩めず、ユーザー依頼のローカル hakua-strata-upstream と scripts/intake.py のみに反映。skill-creator の quick_validate.py、Ruff、--help、実ツリー、存在しない参照、索引欠落、ゼロ埋め、ロック中を検証。skill-regression.json に記録。入力を推定で書換える処理や自動リセットは採らない。正本・自己評価専用資料がこの環境で読めない点は従前の判断を維持し、より厳しい PC 基準で手動レビューした。

## R2・R3 の検証状況

統合エンジンの入力を確定。rot65a.log は単体回帰と generate.cpp 構文検証に成功。現段階では統合ビルド・導入・公開は未完了。試験結果と公開物の記録を追記する。
