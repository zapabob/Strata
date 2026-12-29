# 2026-12-29 Hakua 0.20.0 の端末と推論サーバーを Strata v0.2.45 に統合

## 概要と要求

- TERM-245-01 は fork の native-only 実行、GPU 選択、BasinKV、Engram、Julietta、Muse の画像・Q4D4・HF 対応、DeepSeek 4.1、記憶の同意制御と既存設定を保持すること。
- TERM-245-02 は公式 API、モデル、ミラー、署名、再開、撤回、Vision、Web R4、ツール実行境界の変更を取り込むこと。
- TERM-245-03 は両系統の回帰試験を活用し、未検証の範囲と結果を区別すること。

## 前提と判断

対象は進行中の3方向マージ。共通祖先 `464a7bde8`、ローカル `e04a10c5190bb299fb32469c019fef1a5d434f95`、上流 `233fe3b3d56092434d36943ce7128b102cda3534`。製品番号は 0.20.0、上流の系譜を示す版は 0.2.45 と engine 0.1.97。生成物 `terminal/data/settings-register.json` は統合担当が再生成する。却下済みの Muse 2層ループを再開しない。

PC の両 AGENTS、プロジェクトのマージ元 AGENTS、MILSPECLLMOps、DeepResearch、共通・開始ゲート・Skill Selection・Security・LLMOps・アプリケーション・ネットワーク・Web・Frontend・Python・TypeScript の該当規則、既存の設計・セキュリティ文書と前回の統合記録を確認した。正本 `CLAUDE-FABLE-5.md` の欠落は統合側で記録済みで、本担当でも再確認した。代替の未確認コピーは使わず、厳格な AGENTS と SOP を適用した。固定したローカル Git オブジェクトを照合対象とし、外部通信を伴う調査・依存更新・GPU実行はこの担当の対象外。RAM 誤読の報告を考慮して編集対象の読取と書込後確認を反復した。

## 実装と証跡

- TERM-245-01。公式の新しいプロセス世代・起動管理と独自の子プロセス識別・監査、GPU 役割、ネイティブのモデル選択を併用。HIP 列挙とエンジン版照会にも子用の環境を渡し、元の環境を維持。診断で更新後のコンポーネントを再解決し、組込トークナイザーの判定を保持。
- TERM-245-02。署名を検証する公式ミラー処理に、fork の既定フィードが 404 の時のみ公式の署名済みフィードを最後に試す挙動を統合。設定済みミラーを優先し、暗黙の代替先を他の配布物のミラーに昇格させない。鍵は変更しない。ダウンロード再開とファイル検証、Hub の独自分類、既存設定の移行対象の限定、Qwen4 の特定ファイルの受け渡しと v3 更新のエンジン事前確認、OpenCode と MCP のモデル・ポート識別を整合させた。
- TERM-245-02。Web R4 の履歴と下書きジャーナルから一時メモリ用の入力・鍵・会話を分離。遅延した添付読取と通常履歴の反映を遮断し、鍵変更時に同意と保護対象の表示を解除。ツール禁止時はプロンプトを保ったまま呼び出しを解析しない。Muse は通常の assistant ヘッダと短い橋渡しを生成上限で選ぶ。通常 API の使用量専用最終チャンクと独自監査をともに保持。
- TERM-245-01。Qwen3.8 Dense の登録で表示ラベルが指定された場合のみ、共通の `custom_models.run_fields` で `custom`、`base_family=qwen38_dense`、`base_model=local`、`custom_source` を保存する。確認した入力がフォルダならフォルダの解決済み絶対パスを保持。ID とファイル名は元の生成規則を維持する。
- TERM-245-02。Hub での明示的な登録と取得は、権限を先に確認する CLI へ集約。ワーカーは純粋な `hf_files` で固定リビジョン、ファイル名と URL を再確認。予約済みの Windows フォルダ名も拒否する。既存の `hf_discovery.quant_from_file` と `resolve_gguf` も同じ関数を公開して互換性を保つ。
- TERM-245-03。38件の端末競合に加え、既存 fork 側だけで削られ自動マージに現れなかった API と試験を比較。機能が重なる箇所では新しい公式契約の下で両方を確認する試験を使用。局所変更の対象は下記。自動マージ済みの未編集ファイルは一覧に含めない。

- `terminal/serve/` 内の `frontend.py`、`hy4_kind.py`、`muse_kind.py`、`server.py`、`test_engram_launch.py`、`test_expert_heat.py`、`test_model_card_sampling.py`、`test_muse_dialect.py`、`test_server.py`、`test_web_qwen4_cache_replay.js`、`test_web_start_question.py`
- `terminal/serve/server_parts/` 内の `engines.py`
- `terminal/serve/web/` 内の `app.js`、`chats-ui.js`、`index.html`、`monitor.js`、`test_memory_chat.cjs`、`test_memory_python_server.cjs`
- `terminal/` 内の `setup.py`
- `terminal/strata_cli/` 内の `__init__.py`、`cli.py`、`downloads_cmd.py`、`hf_models_cmd.py`、`tier_update_cmd.py`、`update_cmd.py`
- `terminal/strata_cli/launch/` 内の `catalog.py`、`cmd.py`、`harness.py`、`modelstate.py`、`monitor_ext.py`、`runner.py`、`screens.py`、`store.py`
- `terminal/strata_control/` 内の `cfg_paths.py`、`doctor.py`、`download_files.py`、`download_service.py`、`engram_bridge.py`、`feed.py`、`hf_discovery.py`、`hf_files.py`、`model_scan.py`、`models.py`、`pictures.py`、`qwen38_dense.py`、`qwen4_update.py`、`runtime.py`、`shape_engine.py`
- `terminal/tests/terminal/` 内の `test_custom_models_0223.py`、`test_download_service.py`、`test_feed_aarch64.py`、`test_hf_discovery.py`、`test_launch.py`、`test_launch_monitor.py`、`test_no_debugger_children.py`、`test_qwen4_launch.py`、`test_qwen4_v3_update.py`、`test_runtime_state_pending_wait.py`、`test_tui2_023_versions.py`
- `terminal/tests/` 内の `test_qwen38_dense.py`
- `terminal/tools/` 内の `iq_pack.py`、`qwen4_split_gguf.py`、`strata_mcp.py`、`test_setup_feed_models.py`、`test_setup_model_pins.py`

## 実行コマンドと検証結果

作業コピーのルートで `git show HEAD:...`、`git show 233fe3b3d:...`、`git diff --ignore-cr-at-eol`、`git cat-file --batch` を用いて双方を比較した。Python の AST で関数とクラスの定義、初期化する属性を確認。担当ファイルについて `git -c core.whitespace=cr-at-eol diff --cached --check HEAD -- <個別パス>` と `ruff check --no-cache --select F811,F821,F823,F601,F602,F704,F706,F707,F722 <個別パス>` を実施した。結果はこの記録と該当ケースのテストに対応する。実行結果の抜粋を掲載し、生の会話・プロファイル・キーは保存していない。

再現時は既存の pytest 環境を `$py` に指定する。外部データの取得は行わない。ローカルのテストサーバーと一時フォルダを使用する。試験群を順に再実行できるよう、以下で作業ディレクトリを `terminal` に変更する。

```powershell
Set-Location terminal
$py = 'C:/Dev/kv-proof-tools/reuse/v018/pytest-018/Scripts/python.exe'
$env:PYTHONUTF8 = '1'
$env:PYTHONDONTWRITEBYTECODE = '1'
$env:PYTHONPATH = "$PWD;$PWD/tools;$PWD/../tools"
$env:OPENBLAS_NUM_THREADS = '1'
$env:OMP_NUM_THREADS = '1'
$env:UV_OFFLINE = '1'
$common = @('run', '--offline', '--no-project', '--python', $py, 'python', '-B', '-m', 'pytest', '-q', '-p', 'no:cacheprovider', '--tb=short', '--disable-warnings')
# T01
uv @common tests/terminal/test_download_service.py tests/terminal/test_hf_discovery.py tests/terminal/test_feed_aarch64.py tests/terminal/test_update_feed_memory.py tests/terminal/test_no_debugger_children.py tests/terminal/test_qwen4_launch.py tests/terminal/test_glimmer_launch_choices.py tests/terminal/test_launch.py tools/test_setup_feed_models.py tools/test_setup_model_pins.py tests/terminal/test_model_folder_case.py tests/terminal/test_models_explain.py -k "not FlagsCommand and not GpuRolesFlag" --maxfail=30 --show-capture=no
# T03
uv @common serve/test_muse_dialect.py serve/test_logit_bias.py serve/test_server.py::ToolChoiceNoneKeepsThePrompt serve/test_responses.py serve/test_frontend.py serve/test_reasoning_loop_recovery.py -k "test_muse_dialect or test_logit_bias or ToolChoiceNoneKeepsThePrompt or test_frontend or test_reasoning_loop_recovery or none_keeps_the_tools or compaction_with_tool_choice_none"
# T05
uv @common serve/test_server.py serve/test_model_card_sampling.py tests/terminal/test_launch_monitor.py tests/terminal/test_custom_models_0223.py tests/terminal/test_profiles.py tests/terminal/test_qwen4_v3_update.py tools/test_strata_mcp_track5a.py -k "test_model_card_sampling or test_opencode_uses_only_the_current_models_vision_sample or test_a_qwen4_strata_import_from_a_folder_passes_the_checked_file_to_setup or test_doctor or test_live_doctor or test_qwen4_v3_update or PortsNo8080Spam6475 or test_indented_bare_function_streams_as_it_parses_whole or test_schema_typed_arguments_over_both_apis or test_collect_content_is_null_only_beside_tool_calls or test_usage_in_its_own_last_chunk or test_without_the_option_the_usage_stays_on_the_finish_chunk or test_a_stream_options_that_is_not_an_object_is_ignored or test_same_numbers_as_the_non_streaming_answer or test_resume_line_sets_reused or test_history_and_engine_carry_the_generation or test_live_reused_is_the_resumed_prefix or test_the_live_metrics_row_carries_the_same_reused_number or test_gpu_refusal_on_responses_sends_retry_after_too or test_before_load_refusal_carries_the_commands_own_reason or test_before_load_refusal_without_output_keeps_the_generic_sentence or test_before_load_reason_is_made_safe or test_before_load_that_allows_loads_and_its_output_reaches_the_log or test_the_budget_alias_field_names or test_the_request_s_own_budget_wins_over_the_aliases or test_the_alias_field_order_wins or test_a_bad_alias_is_a_400 or test_an_undeclared_call_names_the_closest_declared_tool_and_runs_nothing or test_closest_declared or test_chat_prompt_identical_for_absent_auto_none or test_messages_prompt_identical_and_count_tokens_parity or test_declared_call_stays_text_on_chat_and_messages or test_history_tool_call_stays_text_under_none or test_deferred_tool_call_stays_text_under_none or test_undeclared_tool_calls_setting_reads_nothing_under_none or test_structured_response_format_is_accepted_with_none or test_model_retrieve_single_and_alias or test_model_retrieve_unknown_returns_404 or test_a_real_reading_is_kept or test_a_wrapped_reading_is_read_again or test_it_is_read_again_once or test_two_cards_keep_their_own_pcie_links or test_the_bottleneck_is_one_real_card_never_a_mix or test_one_card_its_bottleneck_is_that_card_and_none_without_a_reading or test_a_card_with_no_link_reading_stays_missing or test_a_card_narrower_than_it_could_be_shows_the_gap or test_each_card_has_its_own_link_in_gpus or test_a_stop_string_that_ends_on_the_token_cap_is_a_stop or test_qwen4_rejects_video_url_before_answering_text"
# T06
uv @common tests/test_qwen38_dense.py --maxfail=8
# T08
uv @common serve/test_memory_harness.py serve/test_engram_launch.py serve/test_gpu_roles_server.py serve/test_expert_heat.py serve/test_muse_dialect.py serve/test_muse_kind.py serve/test_muse_vision.py serve/test_glimmer_dispatch.py serve/test_qwen4_kind.py serve/test_qwen4_dialect.py serve/test_qwen4_gguf_vision.py serve/test_hy4_kind_unified_plan.py serve/test_inkling_model_routing.py serve/test_inkling_config_effort.py serve/test_effort_paths.py serve/test_config_reasoning_effort_words.py serve/test_dsv41.py serve/test_dsv41_1214.py serve/test_web_start_question.py serve/test_web_api_key.py serve/test_web_history.py serve/test_web_sampling.py serve/test_web_i18n.py tests/terminal/test_v0245_lane1_fixes.py tests/terminal/test_v0245_q4_ctrl_serve_round2.py tests/terminal/test_v0245_q4e_fixes.py tests/terminal/test_v0245_r3_lane1_all.py serve/test_v0245_serve_fixes.py tests/terminal/test_vision_gate_rule.py tests/terminal/test_hf_discovery.py tests/terminal/test_feed_aarch64.py serve/test_inkling_client_budget_cap_7133.py --maxfail=12 -rs
$env:STRATA_UPDATE_FEED = "$PWD/tests/fixtures/missing-offline-feed.json"
$env:STRATA_NO_HANDOVER = "1"
# T09
uv @common tests/terminal/test_launch.py::FlagsCommand tests/terminal/test_launch.py::GpuRolesFlag serve/test_vision_cpu_cap.py tests/terminal/test_launch.py::CatalogRules::test_disk_pass_reads_one_fresh_family_table_per_refresh --maxfail=16 --show-capture=no
# T10
uv @common tests/terminal/test_runtime_state_pending_wait.py tests/terminal/test_retired_entry_points.py tests/terminal/test_launch.py::ConnectCommand::test_opencode_uses_health_to_advertise_image_input tests/terminal/test_qwen4_v3_update.py tools/test_strata_mcp_track5a.py::PortsNo8080Spam6475 serve/test_native_family.py tests/terminal/test_hy4_launch.py tests/terminal/test_launch_hy4_flash.py::test_mtp_boolean_flag_is_not_a_missing_pack tests/terminal/test_no_debugger_children.py tests/terminal/test_tui2_023_versions.py::VersionBump::test_version_prints_product_and_control_build tests/terminal/test_tui2_023_versions.py::UpdateFromTheLastRelease --maxfail=16 -rs --show-capture=no
# T11
uv @common tests/terminal/test_qwen4_launch.py::Quants::test_the_notices_name_the_quant_and_size_the_memory_per_quant tests/terminal/test_hf_discovery.py tools/test_setup_feed_models.py tools/test_setup_model_pins.py tests/terminal/test_launch.py::CatalogRules::test_a_mac_is_judged_by_unified_memory_and_the_words_follow --maxfail=10 -rs --show-capture=no
# T12
uv @common tests/terminal/test_tui2_023_versions.py -rs
# T13
uv @common serve/test_restore_reasoning.py serve/test_reasoning_isolation.py serve/test_monitor.py::Monitor serve/test_inkling_client_budget_cap_7133.py tests/terminal/test_download_service.py::Flow::test_hub_import_needs_all_shards_and_survives_clear --maxfail=10 --show-capture=no -rs
# T14
uv @common serve/test_engram_launch.py tests/test_engram_bridge_and_grammar_moe.py tests/terminal/test_hf_discovery.py tools/test_setup_model_pins.py::InstalledModelsNeedNoNetwork --maxfail=8 -rs
# T15
uv @common tests/terminal/test_qwen4_launch.py::Quants::test_the_notices_name_the_quant_and_size_the_memory_per_quant tests/terminal/test_launch.py::CatalogRules::test_a_mac_is_judged_by_unified_memory_and_the_words_follow tools/test_setup_feed_models.py::TerminalAndApp::test_without_a_list_and_with_ling_unreleased_the_table_is_without_it tools/test_setup_model_pins.py::InstalledModelsNeedNoNetwork::test_the_runtime_has_no_model_host_in_it tools/test_setup_feed_models.py::TerminalAndApp::test_without_a_list_the_table_is_the_same serve/test_engram_launch.py tests/test_engram_bridge_and_grammar_moe.py tests/terminal/test_hf_discovery.py --maxfail=8 -rs
$env:PYTHON = $py
node --check serve/web/app.js
node --check serve/web/chats-ui.js
node --check serve/web/monitor.js
node serve/test_web_qwen4_cache_replay.js
uv run --offline --no-project --python $py node --test --test-concurrency=1 --test-timeout=45000 serve/web/test_memory_chat.cjs serve/web/test_memory_python_server.cjs
```

複数の群は範囲が重なるため合算しない。T01 と T11 は修正途中の記録であり、現在のコードで同じ失敗を再現するものではない。カウントは実行ごとの pytest 最終行による。

|群|対象|結果|
|---|---|---|
|T01|設定・ダウンロード・カタログの広範囲試験|`4 failed, 325 passed, 1 skipped, 47 deselected, 419 subtests passed in 399.47s (0:06:39)`|
|T03|Muse、ツール選択、応答契約|`183 passed, 79 deselected, 342 subtests passed in 34.24s`|
|T05|公式 API の再収録試験と更新・診断|`117 passed, 597 deselected, 81 subtests passed in 56.95s`|
|T06|Qwen3.8 Dense、ラベル、保存対象|`35 passed in 15.30s`|
|T08|v0.2.45 回帰、Web、画像、モデル選択、メモリ|`548 passed, 5 skipped, 443 subtests passed in 234.18s (0:03:54)`|
|T09|CLI フラグ、GPU 役割、Vision CPU 上限、表の更新|`56 passed, 23 subtests passed in 303.17s (0:05:03)`|
|T10|起動制御、Host と Python、Hy4、MCP、更新|`116 passed, 1 skipped, 76 subtests passed in 158.73s (0:02:38)`|
|T11|T01 の4件を含むカタログ・Hub・ピン検査|`1 failed, 63 passed, 241 subtests passed in 261.85s (0:04:21)`|
|T12|版番号、上流記録、更新、配布物の名前|`7 passed in 4.27s`|
|T13|履歴分離・回復、モニター、予算、分割取り込み|`48 passed, 12 subtests passed in 145.46s (0:02:25)`|
|T14|Engram、Grammar MoE、Hub、通信境界|`23 passed, 7 subtests passed in 13.50s`|
|T15|T01 の4件すべてと関連経路の再試験|`24 passed, 7 subtests passed in 37.33s`|

T01 の失敗4件は Qwen4 の公開表示名、Apple のモデル一覧、Ling を非公開にした場合の表、既定の実行経路にモデルホストが含まれないことの検査。T11 で先の3件を解消し、最後の検査で Engram の参照先定数が重複していることを確認した。共通の Hub 定数から元の固定 URL を組み立て、エンジンに渡す明示的な選択子と区別した。追加した Engram の試験には直接 GGUF を示す引数が必要だったため、その前提を入れて T14 を再実施した。T15 で当初の4件を含め再確認した。

- Node 構文検査3ファイル、Qwen4 のストリーム・会話範囲と5ファミリーの推論量設定22件が成功。
- Edge の実画面を含む2ファイルの Node 試験は3件成功。デスクトップとモバイルの表示、遅延したファイル操作、応答中のキー変更、一時入力と履歴の分離を確認した。ローカルの Python HTTP サーバー、模擬推論、Hakua の実書込処理で合成した2主体を使用した。同意ありの主体は1件、もう一方は0件だった。
- 担当65ファイルを照合し、`strata_cli/__init__.py` は製品版を変えずに解消したため、ローカル親との差分は64ファイル。担当範囲の競合と空白エラーは0件。Python 58ファイルの選択した Ruff 規則はすべて合格。

## 自己レビュー、原因と対処

複数の競合解決・回帰失敗・作業完了時の再確認を契機として、変更記録、差分、テスト失敗、再試験を突き合わせた。`agent-self-review-evolution` と `frontend-ui-engineering`はローカルの正本・ミラーで見つからず、PC の AGENTS と SOP に沿って同じ順に手動確認した。要求外の共通設定、スキル、外部サービスは変更していない。

- 差分に現れなかった古い API 欠落を監査した。上流の末尾使用量チャンク、事前フックの拒否理由、実行不能なツールの候補名、読み込み世代別履歴、Qwen4 更新時のエンジン確認、OpenCode の画像可否、MCP のポート確認を復元。サーバーの推論履歴は古い直前メッセージの末尾一致を廃し、認証済み主体、ツール群、履歴全体を区別する上流の処理を保持した。DeepSeek の一律拒否と古い GPU 内部関数名の復活は見送り、独自のネイティブ実行と共通の GPU 判定を残した。
- CLI の GPU 情報照会を監査した結果、テストが想定する子プロセス数と異なった。HIP と版照会に子専用のクラッシュ設定を渡す試験を追加した。Qwen4 の試験で画像用ファイルが計上されなかった原因は不完全なカタログを組み込み型と誤認する条件だった。辞書型のファミリー情報だけを使い、Hy4 のモデルと Engram 用 `.strata` ファイルの欠落確認も戻した。
- カタログのディスク確認では、各行ごとの再構築に伴いエンジン照会が膨らんでいた。更新ごとに最新の表を一度だけ共有し、永続的なキャッシュは使わない。模擬環境での `test_human_plan_changes_nothing` の cProfile 参考値は、表の取得が726回から29回、記録した実行時間が49.790秒から17.502秒に変化した。各1回の局所測定で、実機推論の速度を示すものではない。T09 に含めた `CatalogRules::test_disk_pass_reads_one_fresh_family_table_per_refresh` で1走査ごとの取得回数を確認。
- パス検査を緩める選択肢や、未公開の Ling の期待値を常に除外する選択肢は採用していない。取得先の検査を共通関数に分け、公開・非公開の各テストで固定した状態を比較終了まで維持した。Apple 構成の試験では同名サイズの混同を防ぐため Hy4.1、ローカル Hy4.0、Glimmer、NemoChonk をファミリーごとに確認。Qwen4 の名前は有効なモデル名か上流の公開表示名のどちらかに厳密に照合する。

## 残留リスクと次の確認

ローカルの Windows CPU 試験とモック、ループバック HTTP と Edge での確認に限定した。GPU 実行、実モデル読み込み、公開先・実ネットワークでの取得、署名や認証局の運用、インストーラー作成と上書き、全テストの一括再実行はこの担当では行っていない。Windows 権限が必要なシンボリックリンク、POSIX 固有のモード、DeepSeek 用実トークナイザー、WEBTEST_MODULES を要する追加の履歴ブラウザー群も未確認。手元の Edge 試験は同意・保護されたチャットの経路を対象とする。主担当で設定登録表とパッケージの再生成、統合試験を実施し、配布候補に `hf_files.py` を含めることを確認する。RAM の健全性や正式な規格適合はこの結果から判断できない。
