# Muse CLI の起動引数と統合エンジンの照合

2026-12-30 JST、Codex。3-way 統合中の e04a10c5 と 233fe3b3 を対象に、CLI の新規設定からサーバー起動までを修正した。稼働中の構成や既存設定ファイルは変更していない。

## 背景と判断

- MRC-1　新規セットアップとローカルモデル採用時に DFlash のファイルと引数があるのに drafting が off で保存され、起動時に消えていた。選択されたファイルと生成済み --draft の両方があるときだけ新規設定を dflash2 にする。既存 off、mtp=false の一括移行は行わない。
- MRC-2　統合実行ファイルは画像用の GPU 枚数と研究用の GPU 番号を区別する。engine/include/strata/muse/dispatch.hpp の分類を基準に、共有引数 --ctx、Q4D4、--qsa-index と --gpus の単独数字で判定が変わらないようにした。
- MRC-3　GPU 変更時に画像用の枚数を再計算する。研究用の CSV と PCI 指定は変更しない。Engram 履歴とスロット再利用、複数並行、2 GPU 時の並行数の制約を検証する。

PC の AGENTS、共通 SOP、実装開始ゲート、Skill Selection、DeepResearch、Security、LLMOps、Application Development、Python、プロジェクトの AGENTS、README、セキュリティ・設計文書、前回の Upstream245Terminal ログを確認。deepresearch-defense-standard、milspec-codex-standard、hakua-strata-upstream を適用した。指定の CLAUDE-FABLE-5.md は正本パスに存在せず、親作業で記録済みの欠落を確認し、より厳しい AGENTS と SOP を適用した。ローカルの実装と試験のみに基づく。

## 実装と試験の対応

- MRC-1　terminal/setup.py、terminal/strata_cli/launch/adopt.py、terminal/strata_cli/launch/runner.py、terminal/serve/muse_kind.py。明示 off のときは --draft=FILE も除く。terminal/tests/terminal/test_glimmer_family.py、terminal/tests/terminal/test_glimmer_drafting_apply.py で新規、再起動時の引数、既存 off と mtp=false を検証した。
- MRC-2　terminal/strata_control/engine_component.py で研究用実行名と専用引数を識別。runner.py は研究用の parallel=1 と自動 KV を引数化しない。muse_kind.py で追加引数による経路変更や混在を拒否。terminal/serve/test_glimmer_dispatch.py は両エンジンの専用引数、旧実行名、選択した GPU の変更を検査した。
- MRC-3　terminal/strata_control/glimmer_family.py、terminal/strata_control/engram_bridge.py、runner.py、muse_kind.py。GPU リストと役割指定の両形式に対応。画像用は単体で枚数を省略し、2 枚なら --gpus 2 を 1 回渡す。terminal/serve/test_engram_launch.py で q8 と hf-q8、off の差、--parallel、--batch、スロット履歴を検証した。

## 実行コマンドと結果

Python 3.12.10 の既存の仮想環境を利用。CUDA と HIP を非表示にし、OpenBLAS、OMP、MKL、Rayon は各 1 スレッド。pytest の外部プラグイン自動読込を無効にし、PYTHONPATH に terminal と terminal/tools を設定した。以下は terminal から順次実行した。

```powershell
uv run --offline --no-project --active python -B -m pytest -p no:cacheprovider --tb=short -q serve/test_glimmer_dispatch.py serve/test_engram_launch.py serve/test_muse_kind.py
uv run --offline --no-project --active python -B -m pytest -p no:cacheprovider --tb=short -q tests/terminal/test_glimmer_family.py tests/terminal/test_glimmer_drafting_apply.py tests/terminal/test_glimmer_launch_choices.py
uv run --offline --no-project --active python -B -m pytest -p no:cacheprovider --tb=short -q tests/test_engram_bridge_and_grammar_moe.py tests/terminal/test_gpu_roles.py tests/terminal/test_muse_dsv41.py tests/terminal/test_muse_q8.py serve/test_muse_dialect.py serve/test_muse_vision.py
```

初回は順に 54 件とサブテスト 130 件、29 件、134 件とサブテスト 173 件が合格。以下はルートから実行した。

```powershell
uv run --offline --no-project --active ruff check --no-cache terminal/strata_control/engine_component.py terminal/strata_control/glimmer_family.py terminal/strata_control/engram_bridge.py terminal/strata_cli/launch/adopt.py terminal/strata_cli/launch/runner.py terminal/serve/muse_kind.py terminal/setup.py terminal/serve/test_glimmer_dispatch.py terminal/tests/terminal/test_glimmer_family.py terminal/tests/terminal/test_glimmer_drafting_apply.py terminal/serve/test_engram_launch.py
git diff --check -- terminal/strata_control/engine_component.py terminal/strata_control/glimmer_family.py terminal/strata_control/engram_bridge.py terminal/strata_cli/launch/adopt.py terminal/strata_cli/launch/runner.py terminal/serve/muse_kind.py terminal/setup.py terminal/serve/test_glimmer_dispatch.py terminal/tests/terminal/test_glimmer_family.py terminal/tests/terminal/test_glimmer_drafting_apply.py terminal/serve/test_engram_launch.py
```

Ruff 0.15.22 と git diff --check は合格。Python で dispatch.hpp の arg 比較式から名前を抽出し、研究専用 25 件、画像専用 18 件、値で判別する --gpus が一致することを検査。変更した Python 11 件を os.fsync 後に二度読み、全バイト一致、非空、NUL なし、compile 成功を確認した。

## Host 側と追加で照合した項目

MRC-2 の続きとして、保存済み glimmer_lookahead=off から研究版に画像専用の --glimmer-lookahead off が挿入される問題を test_saved_lookahead_off_is_inert_only_for_research で再現した。muse_kind.py で研究版の保存済み off に限り自動挿入を抑止。生の引数で明示した場合は引き続き混在として拒否する。画像版の無効指定は引き続き引数に残す。

この修正後に画像版のモックが lookahead の受理確認を返さず、新しい試験 1 件で失敗した。画像版の引数検査は実際の server.engine_args の戻り値を照合するよう変更した。研究版は起動処理を通して子プロセスに渡す全引数を比較する。エンジンの受理確認には変更なし。

上記 12 ファイルをまとめて同じオプションで再検査した。最終結果は 218 件とサブテスト 303 件が合格し、所要 23.73 秒。Ruff 11 ファイルも再度合格した。

## 自己レビューと残留リスク

完了前の自己レビューを実施。agent-self-review-evolution の指定ファイルも存在しないため、差分と試験を直接照合した。既存設定を一律に変える案と単独数字を研究用と決め打ちする案を退けた。共通ルール、依存、インストール先には変更なし。

プロセス起動境界はモックで検査した。実モデル、GPU、転送性能、実機のメモリ安定性、GUI は本作業の試験範囲外。再読一致だけでは一過性のビット差の原因は特定できない。統合担当が独立に扱う snapshot と全体ゲート、実行ファイルの経路、上書き後の起動確認を次に照合する。
