# 2026-12-07 split_fast SHA256 pinning (OpenCode)

## 概要

`tools/evolution/qwen4_split_fast.py` (Qwen4-35B-A3B fused GGUF の高速 trunk40 ストリーミングスプリッタ) に
SHA256 pinning を実装した。split 成功時に両ファイルの SHA256 を計算し、stdout に 1 行の JSON として出力する:

```json
{"sha256_pins": {"native_trunk40": "<hex>", "ple_source": "<hex>"}}
```

- `native_trunk40`: 出力ファイルのハッシュ。書き込みパスに統合 (ファイルオブジェクトをラップし、
  ヘッダ/KV/TI/ペイロード/パディングの全バイトが書き込み時にインフライトでハッシュされる → 出力の再読み込み 2 パス不要)。
- `ple_source`: 元 (入力) ファイルのハッシュ。コピー前に 1 MiB チャンクの逐次読みで 1 パス計算
  (コピーはシーク読みでヘッダ領域とドロップ範囲を通らないため、別パスが必須。書き出し前に実施し、
  壊れた/切り詰められたソースを早期に失敗させる)。
- 進捗表示は既存の tqdm スタイル (unit="B", unit_scale=True, desc=ファイル名) に合わせた。
  ソースハッシュパスに専用バー、出力は既存の書き込みバーがそのまま進捗を担う。

PR #8368 のフォローアップコメントで提案された機能。run config 側が後でエンジン起動前の完全性検証に使う想定。

## 背景・要求

- 親セッション (サブエージェントタスク) からの指示: スプリッタに SHA256 pinning を実装、コミットまで行い push はしない。
- 対象ファイルは自己完結ツールで、他の進行中作業 (schemas, research/engine-phases/campaign.py, headless_prompts) と競合しない。
- GPU 使用禁止 (ハッシュは CPU のみ — hashlib のみで実装、GPU 不使用)。

## 前提・判断

### 実装開始ゲート

- `C:\Users\downl\AGENTS.md` が要求する `C:\Users\downl\_docs\prompts\CLAUDE-FABLE-5.md` は **存在しなかった**
  (File not found)。同ファイルの規則に基づき、ブロッカーとしてここに記録し、より厳格な適用可能ルール
  (PC 全体 MILSPEC ベースライン + プロジェクト AGENTS.md + SOP) のみで続行した。コンフリクトは検出していない。
- 適用 SOP: 共通総則 (milspec-codex-standard 経由) → `SOP-Implementation-Start-Gate.md` → `SOP-Python.md`。
  Web/最新情報/一次資料/セキュリティ判断を含まないタスクのため `SOP-DeepResearch.md` は不発火 (Web 検索なし)。
  UI/認証/依存追加なし → Security / Frontend Design SOP も不発火。実装言語は Python。
- 適用 Skill: `milspec-codex-standard` (必須ベースライン)。`deepresearch-defense-standard` は対象外 (調査不要)。

### 環境とインタプリタ判断 (SOP-Python の uv 例外記録)

- `uv` は `C:\Users\downl\.local\bin\uv.exe` に存在するが、本リポジトリに `pyproject.toml` / `uv.lock` はなく、
  プロジェクトの検証ランナー慣行は `python tools/check` (= `sys.executable -m pytest`) である。
- さらにこの PC では `python` が壊れた WindowsApps スタブに解決されるため、実用的なプロジェクトインタプリタは
  `py` (Python 3.12.10, tqdm 4.67.3 / numpy 2.2.6 / pytest 8.3.5 / flake8 7.2.0 搭載) を使用した。
  例外理由とフォールバックコマンドをここに記録する (SOP-Python Allowed Exceptions)。
- Python テストは `py -m pytest ... -p no:randomly` で実行 (理由は「テスト・検証結果」参照)。

### 設計判断

- 入力ハッシュをコピー前の単一逐次パスとした (コピー中のチャンクハッシュやバックグラウンドスレッド併用は、
  ヘッダ領域・ドロップ範囲 (MTP ブロック, PLE テンソル)・アライメントパディングがコピー経路を通らないため
  全ファイルハッシュにならない。HDD でのシーク競合も避ける)。キャッシュウォームと fail-fast も前倒しの利点。
- 出力は `_HashingWriter` で `writer.fout` を透過ラップ。`strata_gguf.GGUFWriter` が `fout` に要求するのは
  `write/tell/flush/close` のみ (実装確認済み) のため、この 4 メソッド + `__getattr__` 転送で透過性を維持。
  短書き込み時は実書込みバイト数のみをハッシュ (`memoryview(data)[:n]`、ゼロコピー)。
- `split_gguf_streaming` の戻り値契約 (`-> int` は終了コード) は変更せず、ピンは stdout JSON で渡す
  (stderr はロギング専用)。`sha256_file()` を公開ヘルパーとして残し、run config 側の検証再利用に備えた。
- 出力ピンの「1 MB チャンク」は入力パスの読みチャンク (1 MiB) として実装。出力側は書き込みチャンク
  (≤32 MiB) をそのままハッシュに流す方がコピー不要で正しいため、再チャンクはしない。

## 変更対象ファイル

- `tools/evolution/qwen4_split_fast.py` (修正): pinning 本体
  - モジュール docstring に pinning 契約を追記
  - `import hashlib`, `import json`, `typing.BinaryIO` 追加、`HASH_CHUNK_BYTES = 1 MiB` 定数追加
  - `sha256_file(path, chunk_bytes=HASH_CHUNK_BYTES, desc=None) -> str` 新設 (tqdm バーは desc 指定時のみ)
  - `_HashingWriter` 新設 (書き込みパス統合ハッシュ)
  - `split_gguf_streaming`: 計画後にソースハッシュパス → 出力書き出しは `_HashingWriter` 経由 →
    `writer.close()` 後に pins を構築し stderr ログ + stdout JSON 1 行
  - 既存の `import strata_gguf` に `# noqa: E402` を付与 (隣接ツール `qwen4_split_gguf.py` と同じ表記。lint 整備のみで挙動変更なし)
- `tools/test_qwen4_split_fast.py` (新規): テスト (後述)
- `_docs/2026-12-07_split_fast_sha256_pinning_OpenCode.md` (新規): 本ログ

## 実装詳細

### ソース (ple_source) ピン

計画ログの直後、出力ファイルに一切触れる前に:

```python
ple_pin = sha256_file(src_path, desc=f"sha256 {src_path.name}")
```

- `sha256_file` は 1 MiB 読みチャンクで `hashlib.sha256` を更新し、tqdm バー (既存の書き込みバーと同スタイル) を更新する。
- `desc=None` で静かにハッシュでき、run config 側の検証から再利用可能。

### 出力 (native_trunk40) ピン — 書き込みパス統合

```python
out_hasher = hashlib.sha256()
writer.fout = _HashingWriter(open(out_path, "wb", buffering=CHUNK_BYTES), out_hasher)
```

以降の全書き込み (手書きヘッダ `struct.pack`、`write_kv_data_to_file()`、TI テーブル、アライメントパッド、
32 MiB ペイロードチャンク、テンソル間パッド) が `_HashingWriter.write()` を通過し、同一ダイジェストに供給される。
`writer.close()` → ラッパーの `close()` → 内部ファイル close の順で、`out_hasher.hexdigest()` が最終ピン。
`tell()` を転送するため既存の `pad_to(writer.fout.tell(), ...)` 計算は無変更で動作する。

### 出力 JSON

```python
print(json.dumps({"sha256_pins": pins}))   # pins = {"native_trunk40": ..., "ple_source": ...}
```

失敗時 (アーキテクチャ不一致の `return 1`、`IOError` 送出) は JSON を出力しない (ピン未生成)。

## 実行コマンド

```powershell
py -m py_compile tools\evolution\qwen4_split_fast.py tools\test_qwen4_split_fast.py
py -m pytest tools\test_qwen4_split_fast.py terminal\tools\test_qwen4_split_gguf.py -p no:randomly -v
py -m pytest tools\test_qwen4_split_fast.py -p no:randomly -q        # repo root 以外 (terminal) cwd でも実行
py -m flake8 --max-line-length 150 tools\evolution\qwen4_split_fast.py tools\test_qwen4_split_fast.py
py C:\Users\downl\AppData\Local\Temp\opencode\smoke_split_pins.py    # CLI サブプロセスの E2E スモーク
git add tools/evolution/qwen4_split_fast.py tools/test_qwen4_split_fast.py _docs/2026-12-07_split_fast_sha256_pinning_OpenCode.md
git commit -m "feat(evolution): ..."   # push はしない
```

## テスト・検証結果

### 単体/E2E テスト (`tools/test_qwen4_split_fast.py`, 実物 36 GB ファイルには触れない)

合成 qwen4exp GGUF フィクスチャ (terminal/tools/test_qwen4_split_gguf.py と同型: マージテンソル + 通常テンソル +
MTP ブロック + PLE テーブル、数 KB) を使用:

1. `test_pins_equal_a_plain_hash_of_both_files` — スプリッタを実行し、
   - stdout が JSON としてパースでき、`sha256_pins` が `native_trunk40` / `ple_source` の 2 キーで 64 桁小文字 hex
   - `ple_source` が入力ファイル全体の `hashlib.sha256` 一直饋ハッシュと一致
   - `native_trunk40` が出力ファイル全体の一直饋ハッシュと一致 (書き込みパス統合ハッシュが全バイトを cover)
   - 出力 GGUF を再読み込みし、マージ分割後のテンソル形状・行データがソース行とバイト一致
     (ハッシュラッパがストリームを壊していないことの証明)。ドロップ対象 (blk.2.mtp, per_layer_token_embd) は不在
2. `test_sha256_file_agrees_across_chunks` — 1 MiB チャンク境界をまたぐ ~3 MiB + 端数データで
   `sha256_file` が一直饋ハッシュと一致 (既定チャンクと 64 KiB チャンクの両方)

結果: **3 passed** (上記 2 件 + 参照実装側 `terminal/tools/test_qwen4_split_gguf.py` 1 件、リグレッション確認)。
repo root と terminal cwd の両方で実行し、cwd 非依存を確認。

### CLI サブプロセス スモーク (実行経路の E2E)

```
exit code: 0
stdout: {"sha256_pins": {"native_trunk40": "f04a51c466763e7ad858c03ce05eedecc0361ecd780419bac40ec33c15ef1fc6", "ple_source": "a1f8cde7d6e5910f7f452ca1783fd9f644d9e6dc16792300776670fd4abde3ff"}}
ple_source matches one-shot hash: True
native_trunk40 matches one-shot hash: True
SMOKE OK
```

### lint / compile

- `py -m py_compile` 両ファイル OK
- `py -m flake8 --max-line-length 150` 両ファイル **クリーン** (0 警告)

### 実行しなかった検証と理由

- `python tools/check` 全体: タスク指示により重いのでスキップ。本変更が触るのは `tools/evolution/` の自己完結ツールと
  `tools/test_*.py` 1 ファイルのみで、py-tools ステップの該当テストは上記で直接実行済み。
- 実物 36 GB GGUF での実行: タスク指示により禁止 (フィクスチャで代替検証)。
- GPU: 使用していない (hashlib は CPU のみ)。

### 環境で発見した問題 (本変更とは無関係、既存)

この PC のグローバル Python 3.12 で `pytest-randomly` + `thinc` の組み合わせが flaky にクラッシュする:

- `pytest_randomly._reseed` は `session_seed + offset (crc32(nodeid) から導出)` を計算し、
  エントリポイントシーダ `thinc.api:fix_random_seed` が**モジュロ 2^32 で丸めずに** `numpy.random.seed` に渡すため、
  和が 2^32 以上になると `ValueError: Seed must be between 0 and 2**32 - 1` で setup/teardown が ERROR になる。
- クラッシュ確率は nodeid の crc32 オフセットに依存 (本タスクの test 2 はオフセットが 2^32 の 94% でほぼ必ず発火)。
  `terminal/tools/test_qwen4_split_gguf.py` 等の既存テストも理論上は同じリスクを持つ (たまたま生存するだけ)。
- 対処: この PC で pytest を回す場合は `-p no:randomly` を付けるか、thinc を別 venv に隔離する。
  本ログの検証はすべて `-p no:randomly` 付きで実施 (テスト本体の挙動には無関係)。
- 本ツールの実装・テストコードはこの問題の影響を受けない (pytest プラグインの問題であり、被テストコードではない)。

## 残留リスク

- 実物 36 GB ファイルでは未実行 (フィクスチャのみ)。実運算での I/O 追加コストはソースの逐次 1 パス分
  (この PC の実績値から 36 GB でおよそ 10〜20 秒程度と推定、未実測)。
- `_HashingWriter` は `strata_gguf.GGUFWriter` が将来 `fout` に `seek` 等の新メソッドを要求した場合、
  `__getattr__` 転送で吸収するが、シークを伴う書き換えをするとハッシュの意味が壊れる (現契約では起きない)。
- `tools/evolution/qwen4_split_fast.py` は intake 時のまま `NEON_TOOLS` にこのワークツリーの絶対パスをハードコードしている
  (既存のまま変更せず)。別チェックアウトから実行するとこのワークツリーの `terminal/tools/strata_gguf.py` を掴む。
  後続タスクで相対解決に直すことを推奨 (次の推奨アクション)。
- クラッシュ時の部分出力ファイル挙動は既存のまま (変更前から IOError で部分ファイルが残る)。
- pytest-randomly/thinc の環境問題は未修繕 (PC のグローバル site-packages の問題であり本リポジトリ外)。

## 次の推奨アクション

1. run config 側の実装: エンジン起動前に `sha256_file()` を再利用して pins を照合する完全性検証
   (harness 側: `{"sha256_pins": {...}}` を stdout からパースして run config に記録)。
2. `NEON_TOOLS` の絶対パスハードコードを相対解決 (`Path(__file__).resolve().parents[1] / "terminal" / "tools"`) に置換。
3. この PC の pytest 実行手順に `-p no:randomly` を標準化するか、thinc を含むグローバル環境の分離を検討。
4. `python tools/check` を次回の統合タイミングで全体実行し、py-tools ステップで本テストが収集されることを確認。
