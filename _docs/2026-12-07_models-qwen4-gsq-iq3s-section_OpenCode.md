# 実装ログ: docs/MODELS.md に Qwen4-35B-A3B GSQ-RCO IQ3_S セクションを追加

- 日付: 2026-12-07
- 実装AI: OpenCode (GLM-5.3-Flash サブエージェント)
- 対象: ワークツリー `C:\Users\downl\.local\share\opencode\worktree\6ac03e\neon-orchid`

## 概要

`docs/MODELS.md` に「Qwen4-35B-A3B GSQ-RCO IQ3_S」のセクションを追加した。
既存の「Qwen4-35B-A3B Uncensored」セクションの直後 (Ornith セクションの前) に
配置し、目次 (On this page) にもアンカー付きで追記した。**コミットはしていない**
(作業ツリー上の未コミット差分として残す)。

## 背景・要求

オーケストレーター session からのサブエージェント指示:

- docs/MODELS.md に Qwen4-35B-A3B GSQ-RCO IQ3_S (trunk40 分割版) のセクションを追加。
- 実測値は条件付きで明記 (docs/DETAILS.md の「Measured on」慣行に従う)。
- コミットしない (作成 + 報告のみ)。
- docs/GSQ_DEPLOYMENT.md が既に存在するため内容を参考にし重複を避ける。
- 他のファイルは触らない。

## 前提・判断

1. **ブロッカー記録 (必須事前読込ファイルの欠落)**: PC 基準
   `C:\Users\downl\AGENTS.md` が実装前に `C:\Users\downl\_docs\prompts\CLAUDE-FABLE-5.md`
   の読込を必須としているが、同ファイルは存在しなかった
   (`_docs\prompts\` 配下に .md なし、`Downloads\CLAUDE-FABLE-5.md` もなし)。
   基準に従いブロッカーをここに記録し、より厳格な適用可能ルール
   (PC-wide MILSPEC baseline、milspec-codex-standard、deepresearch-defense-standard、
   リポジトリ AGENTS.md) のみで作業を続行した。
2. **実装ログの `_docs` 追記について**: 指示の「他のファイルは触らない」は既存
   ファイルの改変禁止と解釈した (GSQ_DEPLOYMENT.md やコード等の編集は一切しない)。
   PC-wide baseline の実装ログ義務は新規ファイルの追加で fulfils し、既存ファイルは
   1 つも変更していない。不要であれば本ログは削除してよい。
3. **重複回避**: 配備手順・run config・制限の詳細はすべて docs/GSQ_DEPLOYMENT.md
   へのリンクに委ね、MODELS.md 側は概要 + 構成ファイル表 + 実測表に絞った。
4. **数値の出所**: 実測値はすべて docs/GSQ_DEPLOYMENT.md と
   `_docs/2026-12-06_release-0117-qwen4-panels_Codex.md` (追記12/19) で確認済みの値のみ
   を使用し、新規の数値は生成していない。ストレージ容量の近い概数で書く箇所は
   配備ページの正確なバイト数 (81,944 B / 993,280 B) を採用した。
5. **ドラフト条件の表記**: 実測 run config は prompt lookup (`--suffix-draft 3`) で、
   DFlash 2 は serve wrapper の drafting 実験とライブチャット確認 (追記19:
   draft 19 中 5 採用, 44.6 tok/s) で使用されているため、
   "drafting on (prompt lookup, with DFlash 2 in the live-chat check)" と両方を
   正確に記載した。
6. **Measured on 行**: 指示要件 (レイヤースプリット auto 0-22/23-39、--kv int8、
   --kv-resident なし版が実測) に加え、配備ページの実測条件と一致させるため
   Windows 11 / 48 GB RAM / control vector on / 単一リクエスト / 標準ベンチ未実施を
   明記した。

## 変更対象ファイル

| ファイル | 変更 |
| --- | --- |
| `docs/MODELS.md` | 目次に 1 行追記 + 新セクション (約 50 行) 追加。他セクションは無変更 |
| `_docs/2026-12-07_models-qwen4-gsq-iq3s-section_OpenCode.md` | 本実装ログ (新規) |

## 実装詳細

追加セクションの構成:

1. 導入: GSQ_DEPLOYMENT.md を「deployment recipe + 実測値」の正本として紹介し、
   Uncensored セクションと同じモデルの別方式 (trunk40 分割 + in-place expert 読み) であることを明記。
2. エンジン要件: IQ2/IQ3 GSQ カーネルを持つ専用ビルド `strata-gsq-iq3s.exe` 必須、
   汎用 q4_lite は "no GPU kernels" で開始時に拒否。
3. 構成ファイル表: trunk40.gguf (15.5 GB) / ngram-IQ4_NL.gguf (10.73 GB, PLE) /
   expert-profile-40x256.bin / 日本語ガード f32 (< 0.01 ms/tok)。
4. 要件 (plain words): `--mmap-experts`、1 セッションずつ、131K でコミット残
   約 2.4 GiB (逼迫時は `--max-context` 引き下げ or ページファイル拡張)、
   `STRATA_VRAM_FREE=device` 推奨 (WDDM の free-VRAM 報告が他プロセス分を引かない盲点対策)。
   ピクチャーはファミリー全体で off。
5. 実測表 (Measured on 条件付き): PP 1,003.9 tok/s (3,937-token 入力) /
   DEC 117.21 tok/s (短文, expert-cache hit 99.6%) / 57.04 tok/s (4K 入力後) /
   VRAM 常駐エキスパート 10,074/10,240 (98.4%)。
6. 品質は採点でなく手動確認 (繁体字・簡体字・英語混入なしの日本語) であること、
   詳細は GSQ_DEPLOYMENT.md と QWEN4_35B.md へのリンク。

## 実行コマンド

```sh
py -3 tools/check --list          # ステップ一覧確認
py -3 tools/check --only docs     # docs チェック (編集後に2回実行)
git status --porcelain            # 変更範囲確認
git diff docs/MODELS.md           # 差分確認
```

## テスト・検証結果

- `py -3 tools/check --only docs`: **passed** (7 checks / 0 failed、1 回目 2m11s、
  編集後の再実行 1m07s)。AGENTS.md の「チェックは変更フォルダだけでなく全体を」に
  ついて、本変更は docs のみであり、docs ステップ (host の typecheck/test/build、
  py-tests、CMake 等を含まないドキュメント検証) が該当ステップ。コードは一行も
  変更していないため他ステップは対象外と判断した。
- `git diff docs/MODELS.md` で目次 1 行 + セクション追加のみを確認。
- アンカー: TOC 追記の `#qwen4-35b-a3b-gsq-rco-iq3_s` と見出しからの GitHub slug
  生成規則が一致することを確認。リンク先 `GSQ_DEPLOYMENT.md` / `QWEN4_35B.md` は
  実在を確認済み。
- エンコード: em dash (U+2014) がファイルに正しく入っていることを grep で確認
  (コンソール表示の `?` は pwsh のコードページ表示上の問題のみ)。

## 残留リスク

- 本ワークツリーには本タスク以前から存在する他者変更がある
  (`engine/include/strata/core/expert_cache.hpp`、`engine/src/core/expert_cache.cpp`、
  `research/engine-phases/campaign.py` の変更と `research/engine-phases/candidate-*.py`
  の未追跡ファイル)。本タスクとは無関係であり、触っていない。
- コミットはしていないため、オーケストレーター側のコミット/廃棄判断に依存する。
- 実測値は単一実行・標準ベンチ未実施であり、セクション内にもその旨を明記済み。
- 必須事前読込 `CLAUDE-FABLE-5.md` が不在のまま作業した (前提・判断 1 参照)。

## 次の推奨アクション

- オーケストレーターが差分を確認し、意図どおりであればコミットする。
- `Pick by memory` の要約表に GSQ-RCO IQ3_S (2 GPU 前提の特殊構成) を載せるかは
  判断が分かれるため今回は見送った。載せる場合は行の注記に「two GPUs, manual setup」
  を推奨。
- `CLAUDE-FABLE-5.md` の所在を確認し、PC baseline の参照先を実態に合わせる。
