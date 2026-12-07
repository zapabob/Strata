# 2026-12-07 GSQ-RCO IQ3_S デプロイガイド新設 (OpenCode)

## 概要

`docs/GSQ_DEPLOYMENT.md` を新設した。Qwen4-35B-A3B GSQ-RCO IQ3_S (trunk40 分割 + 2GPU +
言語ガード) のデプロイ手順と実測値を、fork の docs スタイル (短い文、非技術者向けの説明を先に、
実測値に計測環境を付記) で英語でまとめた。コミットはしない (親セッションが確認後にコミット)。

## 背景・要求

- 親セッション (サブエージェントタスク) からの指示:
  - `docs/GSQ_DEPLOYMENT.md` を作成する。材料はリポジトリ内で確認・引用すること
    (`tools/evolution/qwen4_split_fast.py` commit 7a0fab823、実測値、必要ファイル、run config、注意事項)。
  - fork docs スタイル遵守。日本語ログの実測値の引用は docs/DETAILS.md の慣行に従う
    (Measured on 文 + 出典の _docs ログ明記、未計測範囲の明示)。
  - 厳守: コミットしない、他のファイルは触らない、エンジン起動・GPU 使用禁止。

## 前提・判断

### 実装開始ゲート

- `C:\Users\downl\AGENTS.md` が要求する `C:\Users\downl\_docs\prompts\CLAUDE-FABLE-5.md` は
  存在しなかった (前タスク `2026-12-07_split_fast_sha256_pinning_OpenCode.md` と同じ所見)。
  ブロッカーとしてここに記録し、適用可能なより厳格なルールのみで続行した。
- 適用 SOP: 共通総則 → Implementation Start Gate → (ドキュメントのみのため言語 SOP 不発火)。
  Web 検索・一次資料確認を含まないタスクのため DeepResearch SOP は不発火。
  UI・認証・依存追加なし → Security / Frontend Design SOP も不発火。
- 資料はすべてリポジトリ内と当該 PC の配置物から確認した (Web 検索なし):
  - `tools/evolution/qwen4_split_fast.py` (pinning 契約, stdout JSON)
  - `_docs/2026-12-06_release-0117-qwen4-panels_Codex.md` 追記12/17-22 (GSQ 統合・実測値・死因と修正)
  - `_docs/2026-12-06_Qwen4-35B-A3B_進化的最適化高速化_言語制御_GUI統合_Antigravity.md` (言語ガード・計測環境)
  - `_docs/2026-12-07_split_fast_sha256_pinning_OpenCode.md` (ピン実装)
  - `terminal/strata_control/qwen4_family.py`, `docs/QWEN4_35B.md`, `docs/UNSLOTH_Q4.md`,
    `docs/LOGIT_BIAS.md`, `docs/DETAILS.md` (形式・flag 表記・Measured on 慣行)
  - `engine/src/program/generate.cpp` (IQ2/IQ3 カーネル不在時の拒否文言、`--suffix-draft` 等の flag 実在確認)
  - 配置物の実測 (読み取りのみ): `%LOCALAPPDATA%\Strata\install\strata-qwen4-gsq-rco-iq3s-uncensored.json`
    (実測 run config の根拠)、モデル/パック/言語ガード各ファイルのバイト数

### ドキュメント上の判断

- 実測値はタスク指示の値 (PP 1,003.9 / DEC 117.21 / 98.4% 常駐) を骨格に、
  `_docs` 追記12/19 の補助値 (57.04 tok/s, 44.6 tok/s, キャッシュヒット 99.6%) を出典付きで追記。
  計測環境文は Antigravity ログの対象マシン記載に一致させる。
- 未計測事項を明示: 標準ベンチスイート未実施、品質評価は目視 (スコア化 eval ではない)。
- 汎用エンジンの拒否文言は `engine/src/program/generate.cpp:5508` の書式文字列から引用
  ("... which this engine has no GPU kernels for")。
- run config はインストール実物をそのまま載せ (パスは実機のもの)、要所の flag だけ箇条書きで説明。
- DFlash2 パックは「モデルフォルダに存在するが本番 engine コマンドラインには含まれない」
  と明記 (config の `drafting: off`、`--suffix-draft 3` のみ)。
- 他ファイルへの追加変更 (docs/README の索引追記等) はタスク指示により行わない。

## 変更対象ファイル

- `docs/GSQ_DEPLOYMENT.md` (新規)
- `_docs/2026-12-07_gsq-deployment-doc_OpenCode.md` (新規、本ログ)

## 実装詳細

章立て: What you need (ファイル表 + バイト数) → Preparing the files by hand
(スプリッタ + ピン JSON → iq_pack --compat-bf16 → make_profile → qwen4_lang_guard →
tokenizer 注意) → The engine: the GSQ build only (汎用 q4_lite の拒否文言、配置場所) →
Starting it (run config / GUI モデル一覧 / API 接続、実測 config JSON、flag 解説、
custom キー 4 点の注意) → Speed (measured) (Measured on 文 + 表) → Limits and cautions
(1 セッション、131K コミット残 ~2.4 GiB、WDDM 断片化と再起動、GUI 再 import、
GSQ ビルドがコンポーネント全体と入れ替わる点) → Where the evidence lives (_docs 出典)。

## 実行コマンド

```powershell
py -3 tools/check --only docs   # ドキュメントゲート (結果は下記)
```

## テスト・検証結果

- 引用した数値・パス・flag はすべて出典ファイルとの突合済み
  (run config はインストール実物から、バイト数は配置物の実測から、拒否文言は engine ソースから)。
- `py -3 tools/check --only docs`: **passed (7/7, 0 failed, 0 skipped, 5m37s)** —
  `docs passed`、`check: 1 passed, 0 failed, 0 not run (of 1 steps)`。

## 残留リスク

- 実測値は単一実行・単一要求の記録であり、標準ベンチスイートの値ではない (ドキュメント内にも明記)。
- `docs/README.md` 等の索引への追記はタスク指示により未実施。索引運用がある場合は親セッション側で追加推奨。
- スプリッタの `NEON_TOOLS` 絶対パスハードコードは既存のまま (前タスクの残留リスクを引用)。
- run config の完全性検証 (sha256_pins 照合) は未実装 (前タスクの次アクション)。ドキュメントは
  「ピン行を記録しておけば後から照合できる」水位の記述に留めた。

## 次の推奨アクション

1. 親セッションで内容確認のうえ、`docs/GSQ_DEPLOYMENT.md` と本ログをコミット。
2. docs 索引 (README / MODELS.md の該当節) があるなら本ページへのリンクを追加。
3. run config 側の sha256_pins 照合を実装したら、本ドキュメントの手順 1 に検証手順を追記。
