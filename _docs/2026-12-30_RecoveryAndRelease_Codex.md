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

## R2・アプリ側の統合確認（00:39 JST）

- 統合エンジンの親は `a251d1ca4fea3f8c2ecba75f8c3a6e9575aa30a8`、engine ツリーは `4e71b5d8ad207d6cbb3573a88a5be38cb505710f`。C:/Dev/u65 の分離チェックアウトから `node tools/build_hakua_engine.mjs` を CUDA 13.5、SM 86 と 120、単一ジョブで実行中。以前の中断オブジェクトを使わない。
- C:/Dev/vfc19 以下の job-hfix65a、recover64/full-harness-hashes.json で中断分を含めた 23,451 ファイルの復旧を確認。upstream52/hpin66a.log は公式 0.4.0 の 14 パッチに対する検査、カードと 81 通知、ローカル応答と手動承認が 1 回だけ発火する起動試験に合格。
- 旧テストでコンストラクタを差し替えた際、フォルダー名の大文字小文字判定がグローバル名を参照し誤動作していた。Catalog 自身への静的な束縛に変更。差し替え、既存インスタンスからの呼出しを対象に test_model_folder_case.py を拡張。先行 snapshot の失敗は最終合格に数えない。
- 署名なしの手動配布、ウィンドウ制御、起動オプションの区分をデスクトップ、ホスト、CLI の各記録に記載。C++ と両言語で研究専用 25 個、画像専用 18 個を照合。CLI 218 件とサブテスト 303 件、Host 84 件が限定回帰に合格。
- カード配布物と通知の改変、欠落、混入を app/desktop/scripts/cards-integrity.test.mjs に追加。ct66b は環境変数 STRATA_NATIVE_ONLY=1 が旧レーン用テストに伝播し、CUDA 12 を一般レーンより手前で拒否。ct67a は本番の外でプロファイルを分離し、native-only と通常レーン両方で `node --test --test-concurrency=1` 7 件すべてに合格。拒否条件もテスト期待値も変更していない。
- `python tools/check --only host-typecheck,host-build --jobs 1` は C:/Dev/ck-hb67a で 2 ステップ合格。app/host で `node scripts/test.mjs --test-reporter=tap tests/muse-engram-browser.test.mjs tests/basinkv.test.mjs tests/draft-layer.test.mjs` は upstream52/pw67a-{1,2,3}.log で各 17 件合格、失敗・スキップ 0。ブラウザーは Playwright、モデルと通信はテスト用。公開 UI と実際のインストール先については別途検査。
- Rust は Cargo.lock の固定アーカイブ 320 件を再照合し、展開したソース 10,108 件が一致。upstream52/src-tauri-checked66.json。再起動後の疑義が残るため CLI の配布直前にも、旧検証済み Python 部分と、新しいコミットの各ファイルを対応付けて独立に期待値を作る。

## R2・統合エンジンのトークナイザー書き出し

- 先行 app-gate の run-sites で、従来は専用実行ファイルだけを許可し、統合プログラムを GUI から起動できない問題を検出。setup.py の run で、shape_engine.find("glimmer", backend="cuda", full=True) の結果が統合コンポーネントと判定され、選択済み実行ファイルの絶対パスが一致した際にのみ、固定の --family muse-glimmer --glimmer-image --export-tokenizer と入力・出力の 2 引数を許可。検査前の未選択パスに能力照会をしない。既存の専用版と Windows の非 ASCII パス処理は維持する。
- tools/release/app_mode_install_gate.py では固定の引数列を構文木で検査し、実際の glimmer_tokenizer_dir、run と模擬コンポーネント・子プロセスを使う再現試験を追加。許可リストへの例外追加や任意のセレクターの受理は見送った。tools/test_app_mode_install_gate.py と terminal/tests/terminal/test_ctrl_0242_fixes.py に拒否回帰を追加。前者と後者および test_glimmer_family.py の pytest は 27 件合格（upstream52/tg68a.log）。静的検査 65 箇所と 107 呼出し、追加した統合版の記録に合格（upstream52/ig68a.log）。
- C:/Dev/ck-doc66a/snapshot.xml で先行試験の失敗 462 件が同じ _folder_trace 例外と確認。修正後のフォルダー判定・初回起動・起動停止試験は 26 件と 78 サブテスト合格（upstream52/sc66c.log）。docs と Ruff の先行検査も合格した。最終判定は修正後の全件試験と実際の配布物で行う。

## R2・Windows の CLI 配布照合

- 先行 CLI は 29 モデル・7 ファミリーのインストール検査、26 wheel、3,726 ファイル、18 起動プランに合格したが、別に作った manifest と 6 件ずれたため保留。C:/Dev/vfc19/cli68a-verified.json と cp68a-expected.json を照合。変化は charset-normalizer、idna、markdown-it-py、NumPy、Pygments、tqdm の .dist-info/RECORD にある既に削除されたスクリプト 7 本のハッシュのみ。ビルドごとに絶対パスが違う pip のランチャーに由来し、ビット反転とは区別する。
- tools/packaging/package_terminal.py で実際に削除する Windows 用の実行ファイルに対応する行だけを管理対象から除外。異なるパス、未削除の項目、引用符を含む CSV を維持。terminal/tests/test_hakua_package.py で検証。先行試験は clean checkout に wheel のバイナリがある前提で失敗し、固定済みの実ファイルと RECEIPT.md、lock の SHA-256 が合うことを確認した。テストは一時領域にある vendor の有無を両方検査する形に更新。実配布では引き続きオフラインの wheelhouse と --require-hashes を使用する。
- pytest terminal/tests/test_hakua_package.py tools/test_app_mode_install_gate.py terminal/tests/terminal/test_ctrl_0242_fixes.py は 18 件合格（upstream52/pr70b.log）。変更箇所の Ruff と git diff --check 合格。再構築の独立した期待値は検査済み Python の既知 7 行のみを除き、他のファイルは Git オブジェクトと比較する。ハッシュ比較自体は省略しない。
- 進捗を残し、Flash Next の Ninja 1 と Q4 Lite の Ninja 4 を別ディレクトリで実行中。2026-12-30 01:02 JST に 2 プロセス直下で 1 本と 4 本を確認。いずれも同一のエンジンコミットを入力とする。Engram はユーザー指定により既存の推論設定を維持したまま、検証用アダプターで別途動作確認する。

## R2・CLI、GUI、Engram の照合と終了時の訂正

- 3f02c633 の Control を `python -B tools/packaging/package_terminal.py --keep-staging` と `app/desktop/scripts/stage-control.py --check` で再構築。配布前 3,726 ファイル、26 wheel、動作確認 29 モデル・7 系統。独立に生成した期待一覧の SHA-256 は `91da02495ed6f76d48b344e74eeff5d03a3a0d5afbde14df5d60f379f974d616`。アーカイブ・抽出物・再配置後を照合。圧縮ファイル、modelstate.py、libcrypto-3-x64.pdb の通常・非キャッシュ読取で差分 0。証跡は検証領域 vfc19 の cli70a-verified.json、cli70a-plans.json、cli70a{zip,state,pdb}.json、swap71-result.json。旧ステージは保持した。
- `cargo test --locked --offline --release --features native-only,tauri/custom-protocol --jobs 1` で 100 件合格。通常除外の `tests::host_profile_real_process` も別実行し、環境変数を変更した子プロセスを含め合格。upstream52/rt66a.log を参照。
- GUI と CLI の検証でステージ済みの 20 ファイルの一致、9 設定、27 通りの経路、古い引数 18 通り、意図した拒否 Python 87 件、Host 8 件を確認（pack73/cm73a/report.json）。Node の制限付き実行が fsync を拒否するため、拒否で旧設定と一時ファイルの扱いを検査し、別の隔離した標準起動で実際の書込み確定を 11 回確認した。既知フォルダーはテスト環境内の固定値を返し、外部実行と外部通信は拒否した。製品のファイル保全機能は変えていない。単に存在しない strata.exe を指定するだけで画像選択を期待した試験は誤り。能力のない場合と応答を模擬した場合を分離し、実バイナリでも確認予定。
- ユーザーの指定で学習済みではない試験用アダプターを隔離検証にだけ使用する。通常の設定を変更しない。実ファイル全体の SHA-256 は別途取得時の記録（d84dcdef7b153330554f89c54070152486b12b8f の Q8_0、208,902,215,392 バイト）に依拠。今回はヘッダーと端の 3 行を確認し、`cl /std:c++20 /O2` でビルドした同一ソースの RankedMap と NvmeQ8RowCache で 1024,8134 の 48 行を読み取った。独立に fp16 尺度と int8 値から復号した 12,288 要素とビット一致、最大誤差と RMSE は 0。初回 13,056 バイト、再参照 48 ヒット、追加 0 バイト。範囲外 4 件を拒否。論理読出し量であり物理ディスクの転送量ではない。job-er71a/report.json に記録。
- 同じ PC の試験用 Muse GGUF の通常読取と非キャッシュ読取に 6 箇所で各 1 bit 差。過去の差分を含めた 7 ブロックを 2 コピーで再読すると基準値に一致。その後メモリマップ全体が一致した後で 5 ブロックに差を検出した（md72a.json、job-dg72a/report.json、job-mm72a/report.json）。ユーザー原本に書込みを行っていない。原因が RAM、ドライバー、記憶装置のいずれかは確定できない。

### 終了時の再要求と受入試験

- `app/host/server/agent/agent-bridge.mjs` の close はセッション所有者の保管先を閉じる。直後の runTurn で所有確認を先に呼ぶと、閉じた保管先を復元すべき破損として扱っていた。allowWork の入口で checkOpen を先に実行し、終了時には bridge-closed で拒否。稼働時の所有確認、更新停止、非アクティブ会話の拒否は保持した。
- `app/host/tests/agent-bridge.test.mjs` は拒否の型、コード、メッセージ、再起動されないことを確認する。実 Harness を指定し `node scripts/test.mjs --test-reporter=tap --test-name-pattern="closing during cold startup" tests/agent-bridge.test.mjs` を実行。修正前は誤った復旧要求を再現、修正後は 1 件合格（hh73a、hh74a）。同時負荷時に時間切れ等になったフォルダー試験とモデル交代の試験は条件、制限時間を変えず単独で合格（hh73a の最初の試験、hh74b）。全件合格とは区別する。
- 自己レビューではセッション障害を一律に無視する案、通常設定への試験アダプター登録、書込み確定を省略する案を不採用。今回の診断用手順を有効な配布設定にしない。

### 登録済み 0.16.0 の復旧と 0.20.0 への移行準備

- 要求 R-CLI。登録先のディレクトリ名は 0.17.0 だが、Windows の両レジストリビューと GUI、Host の実体は 0.16.0。見つかった Control は Python 関連の 4 ファイルだけだった。欠損の発生時期と原因は特定できていない。別の Programs 配下のインストールを流用せず、検証済み 0.16.0 portable ZIP（SHA-256 5b1f37f634d1f5df828d62f6f0c37dc495083a43dc5a653e5bca4fdeaaa364cc）で欠損を補った。
- ローカル証跡は C:/Dev/vfc19 配下。checkreg73.py、rec73.py と control74.py を隔離 Python で実行。ir73a の事前棚卸しと rc73a の別置き検査で 3,719 件の欠損を確認し、fix74a が元の 4 件を job-fix74a/previous-incomplete-control に退避。登録先 Control 3,723 件を検証して既存の strata.cmd で 0.16.0 の起動を確認。pack37/protect.ps1 による kept74 と vault74a の保全対象 21 項目に差なし。これは旧 CLI の復旧である。
- R-RESTORE。初回バックアップは旧 portable と異なる host/server/native-settings.mjs 1 件を検知して停止。照合した 1 行の差は利用中の Fast-Weight KV 既定 Off の反映だった。元の内容と証明済み 0.19.0 画像エンジン一式、アンインストーラをそれぞれ別のハッシュで固定し、backup76.py で job-rb76a/registered-pre-0200.zip に 27,611 件を保存。全項目を ZIP から照合後、direct20.py で非キャッシュ再読。vrd76a と SHA-256 0803d618888dbed11c22855e94d934eaae7ee56b5567a16699c851e7c9ddf0c8 が一致。非公開の復旧用に限定する。
- R-DEFAULT。app/host/server/native-settings.mjs の選択順と既定表示を、稼働中の旧版、catalog、Python 正規化、C++ の環境変数未設定時と同じ Off に修正。draft-layer.test.mjs 12 件合格（fw76b）。いずれも個人の設定ファイルには書き込まない。
- R-HOST。メモリを使う 6 件が既定 Off の一時プロファイルに対して実行されていた。実 Harness の agent-host.test.mjs で初期 Off 確認後、対象のときだけ POST /api/agent/memory で明示的に有効化し、応答を確認。hh75b の再現から hh76a は 6 件合格。親スイート実行中の初回失敗は別に集計。
- R-CONTROL。旧プレビューで許容していた 4 KiB 以内の余白差は診断に保持し、既知名称と規定長の両方が合う時だけサイズ固定とする。完全性の SHA-256 は別途必要。画像未対応の projector と Universal の Llama 候補、未対応の idefics3 は別々に試験。bench の CLI 試験はソースの文字列一致を、実際の引数解釈と run に渡した profile、hash_model、engine_mode の検査に変更。
- R-LINK。terminal/strata_control/benchmarking.py はリース、取消し、結果参照のディレクトリ検査を共通化し、再解析ポイントを拒否。2 系統の test_bench で Windows の実ジャンクションを使用。ファイルリンクは権限不足の WinError 1314 を確認（link76a）。tests/fixtures/file_link.py は実シンボリックリンクを優先し、このエラーに限り同じ内容のハードリンクと lstat の型の模擬を使う。Windows の実ファイルシンボリックリンクは未検証。実機能の検査条件は変更せず、OS 権限も変更していない。
- 実行は job-fp76e/do.ps1 等に記録した python -B -m pytest -q -p no:cacheprovider --tb=short と node scripts/test.mjs --test-reporter=tap。先行 fp76d では負荷中の開始期限を超えた。期限は変更せず fp76e は 37 件とサブテスト 2 件、link76b は 3 件合格。変更 Python の ruff check と git diff --check は合格。自己レビューでは権限昇格、サイズ近似での固定版扱い、メモリの一律有効化を却下。全体回帰、両エンジン、上書き、配布の完了判定は個別に行う。

## R4・配布用 CLI 再作成、配置変更後の回帰試験

- UPG-04。cb044563df94dac7d2ad6d7b528ae05cd6831351 の Control を再作成。確認した一式は 3,726 ファイル、26 wheel。アーカイブの SHA-256 は `a2196741afa0e14b77572ff381ec7ce72a2817620ce01ff5a36defdd4c8761e4`。以前差があった modelstate.py と libcrypto-3-x64.pdb も個別に通常読取りと非キャッシュ読取りが一致した。証跡は検証領域の cp76a-expected.json、cli76a-{verified,plans}.json と cli76a{zip,state,pdb}.json。配布用ディレクトリに移し、旧ステージは別途保持。登録済みアプリへの上書きはまだ行っていない。
- `python -B tools/packaging/package_terminal.py --keep-staging`、`python -B app/desktop/scripts/stage-control.py --check`、隔離した GUI・CLI 検査（job-cli76a、job-sw77a、job-cm77a 各 do.ps1 を参照）。18 プラン、29 モデル・7 系統の試験を通過。選択と拒否の件数は R2 と同じ。ag71a の app-gate は 9 件合格。配布前の全体試験と別集計。
- REG-04。terminal/tests 直下の旧テストで terminal/tests/terminal と同じ相対パスを使い、実際のファイルより 1 階層上を調べる不具合を確認。対応するファイルと AST を照合して 101 ファイルの参照先を補正。異なるケースがあるため古い方の一括削除は却下した。pr78a で残った誤りは、廃止した source_of、DSV41 のリポジトリ標識を実行対象とする誤検出、型選択を関数化する前の照合。パッケージ処理の app_path、標識を検査する AST 節、Q36 の FP32・FP16・INT8・Q4 の切替と確保量の試験を現行ソースに合わせた。両配置を合わせた 102 ファイルの試験定義 1,694 件を維持し、各ファイルのアサーション数は減少なし、スキップ指定数は不変。upstream52 の legacy77-result.json と layout78-compare.json を参照。これらの件数は実行合格数には含めない。
- HOST-04。agent-bridge.mjs は中断したファイル操作を目標の継続時に限り案内し、元の目標は保存したままとした。plan.mjs との連携で、実際に開いたページを検索証拠に反映。深い調査では未読の出典を除外し、通常の調査では未読の表示を保持した。成功したリダイレクトの最終 URL とフラグメントを分けて扱う。上限停止、メモリの利用記録、検索用の実 Harness などを `node scripts/test.mjs --test-reporter=tap` で単独再現し、hh77f は 4 件、dr77a は 5 件が合格。
- QA 自己レビュー。複数回の検証エラーが契機。期限・権限の変更や上位の規約の緩和は行わず、ソースの実配置、実装の引数、試験環境と再現性を個別に点検した。r78a の `python -B tools/check --only docs,ruff` は両方合格。ネイティブコンパイラ異常、ホストの言語設定への依存、長時間の一括回帰は引き続き確認する。

## R5・実機ビルドと試験の修復

- REQ-NATIVE-05。ユーザーの5並列指定により、CUDA 13.5、C++20、C11の統合版は初回に Ninja -j 5 を使用。旧 b65f、b65q の HY4 関数ポインタの引数不足を 519998d657e2056ff6adbcbd700162e96953e94d で修正。hy79t の4件と2件、hy79pre の sm_86、sm_120 両方のフロントエンドを通過。旧 b79f の ptxas 異常終了と2件の一時 PTX エラーは記録を保存して不採用。旧オブジェクトは使わない。新しいディレクトリで開始し、upstream52/observed81r.json で実行時に直下5件も確認した。詳細は同日付 CudaPtxRecheck ログ。RAM の原因は未確定。
- REQ-BRIDGE-05。利用者はローカルの実ファイルと学習済みではない試験アダプターでの確認を指定。標準設定と音声設定を保持する。er71a の単独試験は実ファイル48行、12,288要素の FP64 一致と境界外等4件の拒否を確認。実推論の合格を意味しない。配布物にモデルや個人のアダプターは含めない。
- TEST-05。段階的な配置変更に伴い、旧・新両試験群でテスト用のリポジトリ相対パス、GPU欄、設定、Dockerの配布対象と実行コンテキストの不整合を修正。重複しない旧試験も保持した。docker配布はルート版番号と既存依存ファイルも含める。pr78b 39件と追加9件、dock79c 59件と追加3件（7件スキップ）、pf79c 79件（1件スキップ）、pf80a 16件、pf81c 10件が合格。意味の異なる見送りと無効指定を同じにせず、実機の構成を偽のテスト条件に混ぜない。
- HOST-05。WindowsのANSI入出力、ワイルドカード、PowerShellの例外型、ロックされたファイルの再現、試験終了直後のディレクトリ解放を修正。enc81c で54件合格。英語を検査する描画テストでは英語環境を明示し、実運用の表示言語は維持。hh79e 33件、hh81a 8件合格。hb78a は型検査とホストビルド、pw78b は日本語の保存と再読込、KV・投機ルーティングを含む18件を3回合格。r82a で docs と Ruff 合格。この後の変更は別に再確認する。
- QA自己レビュー。高負荷での時間切れと実際に再現する期待値の陳腐化を個別に区別した。ホストの一括試験とPython全体の検査は進行中。判定基準を下げず、失敗の再確認は独立にログを保存。CPUアフィニティの拡張は自分で開始した検査プロセスだけに適用し、Idle 優先度を維持した。OSの設定変更と再起動はしていない。ローカル証跡は C:/Dev/vfc19/upstream52 とジョブ別出力に保存。
