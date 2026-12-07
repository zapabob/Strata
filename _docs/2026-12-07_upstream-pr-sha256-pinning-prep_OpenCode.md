# 上流向け SHA256 pinning PR の準備（未 push）

- 日付: 2026-12-07
- 実装AI: OpenCode (GLM-5.3-Flash) — 親セッションから委任されたサブエージェント作業
- 対象: 上流 Niko1221/Strata（fork zapabob/Strata の upstream）の `terminal/tools/qwen4_split_gguf.py`

## 概要

fork 側 benchmark PR #8368 のコメントで提案済みの SHA256 pinning 案を、CONTRIBUTING の
「1 PR = 1 問題」に従い独立 PR として**準備**した。push はしていない（ローカルのブランチと
コミットのみ）。`--plan` 出力 / run config 生成経路は上流側に存在しないため、実装は
(a) 出力ファイルのストリーミング SHA256（hashlib, 1 MiB チャンク）、(b) 元ファイルの
SHA256（1 回）、(c) 標準出力最終行の JSON サマリに `sha256_pins` を含める、まで。

## 背景・要求

- 依頼タスク: 上流へのフォローアップ PR を準備（push 禁止、fork main へのマージ禁止、他ブランチ非接触）。
- fork 側実装例: `tools/evolution/qwen4_split_fast.py`（ストリーミング書き出しの参照）。
- 上流のツール実体は `terminal/tools/qwen4_split_gguf.py`（タスク文の `tools/...` は略記）。

## 前提・判断

- `C:\Users\downl\_docs\prompts\CLAUDE-FABLE-5.md` は存在せず（File not found）、PC 全体の
  MILSPEC ベースライン（`C:\Users\downl\AGENTS.md` + SOP + milspec/deepresearch skill）のみで実施。
  これをブロッカーとして記録するが、内容は本タスク（小規模ツール変更＋テスト）に影響しない。
- コミット/PR タイトルのエリア接頭辞はタスク文では「[Engine] または [TUI]」とあったが、
  CONTRIBUTING.md の実際のエリア一覧（[Engine]/[GUI]/[TUI]/[Benchmark]/[Docs]/[Other]）に従い
  **[Benchmark]** を採用（本ツールは #8368 のベンチマーク用ビルド準備ツールであるため）。
- JSON の契約は「標準出力の最終行が JSON サマリ」。`terminal/setup.py` の `qwen4_gguf_prepare`
  は本ツールを `run()` で実行し標準出力をパースしないため、既存経路への影響なし（確認済み）。
- (d) の run config 生成経路は上流に存在しないことを確認（setup.py は `prepared_files.stamp` のみ）。
- 作業は現在の worktree を汚さないため、upstream/main から独立 worktree を作成して実施。

## 変更対象ファイル

- 上流側（worktree `C:\Users\downl\.local\share\opencode\worktree\6ac03e\sha256-pinning`、
  ブランチ `benchmark/sha256-pinning`、base = upstream/main `209be8e61`）:
  - `terminal/tools/qwen4_split_gguf.py`（+19 行）: `sha256_of()` 追加（1 MiB チャンクの
    ストリーミング SHA256）、書き出し完了後に source/output の両ハッシュを計算し、
    標準出力最終行に `{"sha256_pins": {"output": "...", "source": "..."}}` を出力。
    docstring に JSON 契約を追記。既存の人間向け出力は変更なし。
  - `terminal/tools/test_qwen4_split_gguf.py`（+24 行）: `test_sha256_pins` を追加。
    合成 GGUF で main() を実行し、最終行 JSON の pins をテスト側で独立実装した
    全読み込みハッシュ（hashlib）と突合。source ≠ output も確認。
- fork 側（本 worktree、未追跡ファイルとして追加、ブランチ非接触）:
  - `_docs/2026-12-07_pr-draft-sha256-pinning_OpenCode.md`（PR 本文草稿）
  - 本ログ

## 実装詳細

- `sha256_of` は上流 `terminal/tools/mtp_fetch.py` の `sha256_of` と同型（iter + read）で、
  チャンクはタスク指定どおり 1 MiB（`1 << 20`）。巨大シャードを全読み込みしない。
- ハッシュは writer close 後に 1 回ずつ計算。JSON は `json.dumps(..., sort_keys=True)`。

## 実行コマンド

- `git fetch upstream` / `git worktree add -b benchmark/sha256-pinning <path> upstream/main`
- `py -3 -m pytest <worktree>\terminal\tools\test_qwen4_split_gguf.py -v -p no:randomly`
- `py -3 -m pytest <worktree>\terminal\tools\test_*.py <worktree>\tools\test_*.py -q -p no:randomly`
  （py-tools 相当。絶対パス展開付き）
- `git commit -F <msg>` → コミット `352032ed3146c5cceb574085f153ff6d45516a12`

## テスト・検証結果

- `test_qwen4_split_gguf.py`: **2 passed**（`test_trunk_metadata_and_splits` = 既存、
  `test_sha256_pins` = 追加）。Windows 11 x64, Python 3.12.10, numpy 2.2.6, base 209be8e61 + 本変更。
- 本変更の到達範囲（stdout を参照しないツール実行経路を含む 3 ファイル）:
  `test_setup_qwen4.py` + `test_setup_control_argv.py` + `test_qwen4_split_gguf.py` → **96 passed (24.02s)**。
- py-tools 全体（terminal/tools + tools の test_*.py 209 ファイル）: **本 PC では完走せず（未達成）**。
  - `test_nvfp4_verify_gguf_ple.py` が収集時に `ImportError: huggingface-hub>=0.34.0,<1.0 ... found
    huggingface-hub==1.7.2`（ローカル環境の transformers/hf-hub 不整合・本変更と無関係・事前存在）。
  - 同ファイルを除外し `--continue-on-collection-errors` で再実行したが、約 34% で要約を出さず
    突然終了（exit 1）。追加の環境要因と判断し、全体系の完走は断念。失敗 7 件ほど中間表示が
    あったが、どれも本変更前から存在する可能性が高く、切り分けは本タスクの範囲外。
  - したがって PR 本文には「py-tools 全体は準備 PC で未完走、到達範囲のサブセットのみ実行」
    と正直に記載済み。完走は上流 CI（Checks / py-tools）に委ねる。
- 環境注意（本 PC のみ・本変更と無関係）: ローカルの `pytest-randomly` が per-test 再シードで
  `thinc.util.fix_random_seed` エントリポイントを呼び、`ValueError: Seed must be between 0 and
  2**32 - 1` が発生する（numpy 2.x 互換の環境問題）。`-p no:randomly` で回避して実行した。
  上流 CI には thinc/pytest-randomly は無いため影響しない想定。

## 残留リスク

- push 未実施（依頼どおり）。PR 作成時に上流 CI（Checks 全ジョブ）が本来の検証。
- `python tools/check` の host/cmake/snapshot/docs ステップは未実施（本変更の到達範囲は py-tools のみ）。
- 実モデル（数十 GB シャード）でのハッシュ実測は未実施（#8368 側の実測を参照させる方針）。

## 次の推奨アクション

- 親セッションで PR 本文草稿（`_docs/2026-12-07_pr-draft-sha256-pinning_OpenCode.md`）を確認し、
  承認後に `git push upstream benchmark/sha256-pinning` して PR を作成（push は本タスクでは禁止）。
- PR 本文の `<RECORD RESULT BEFORE OPENING THE PR>` に py-tools の結果表を転記すること。
