# Upstream 0.2.45 の Metal 統合確認

作業開始日 2026-12-29 JST、担当 Codex、対象 Hakua 0.20.0。

## 概要と要求

- M245-01　自動統合結果に残った `ds4_rt_mm`、`ds4_rt_gpu`、`strata_ds4` の二重定義を解消し、公式 TP・DS4 の現在の構成を維持する。
- M245-02　独自の QSA 初期値、Metal 4 画像演算、独自の比較試験を現在の API に接続する。
- M245-03　同種の構成漏れ、プリプロセッサ不整合を調べ、Windows 上で可能な軽量な静的検査を追加する。

## 前提と判断

共通祖先 `464a7bde8c67caf98a65a971fa8bc9856720941c`、独自 HEAD `e04a10c5190bb299fb32469c019fef1a5d434f95`、公式 MERGE_HEAD `233fe3b3d56092434d36943ce7128b102cda3534` の各ソースと自動統合した index を比較した。開始時点で Metal 配下に未解消の競合や未ステージの変更はなく、構成上の重複は Git の競合検出に現れていなかった。

PC とプロジェクトの AGENTS、milspec-codex-standard、deepresearch-defense-standard、共通・実装開始ゲート・Skill Selection・Security・DeepResearch・LLMOps・Application Development・C++・C・Python の各 SOP、README、設計とセキュリティ文書、既存ログ・Metal 試験と配布構成を参照。PC 正本 `CLAUDE-FABLE-5.md` は開始時の再確認でも欠落しており、親作業の記録に従い厳格な AGENTS と SOP を適用。対象は指定されたローカルの3版に限定し、外部取得、依存導入、実機測定、ビルド、コミットを行わない。メモリ読み取りの不安定さについては書き換え前後に再読し、保存結果を照合する。原因は未確定。

## 実装と変更対象

- M245-01　`engine/metal/CMakeLists.txt` で旧ブロックと新ブロックの併存を解消した。公式の `src/dsv41` と共有の `engine/src/dsv41` を採用し、direct GGUF、CPU Q10、専用 runtime オブジェクト、MSL の配布先解決、TP などの上流変更を維持。古い `src/engine` 内の DS4 ホスト5本と、`stubs_0237.cpp` と重なる `stubs_ds4.cpp` は GLOB から除外し、ファイルは保存。旧ブロックの存在しない TQ ソースへの参照を解消した。CPU 専門家プールの旧設定時にも DS4 が要求する `strata_quant` を構成する。
- M245-02　同ファイルで Hakua の版、`native_qsa_indexer_defaults.cpp`、各独自テストを維持。既定構成は公式どおり ggml 不要。`dsu_ref_vs_ggml` は汎用試験 GLOB から除き、`STRATA_BUILD_TESTS` 有効かつ ggml 比較用ライブラリを構成した時のみ1回登録する。
- M245-01/02　`engine/metal/src/mtl_rt.mm` と `engine/metal/src/mtl_rt.h` で孤立した条件分岐と重複する解放処理を解消。公式の遅延解放、非連続範囲、バッファ寿命管理を維持。追加の MSL ファイルが読めない場合は `compile_try` が失敗を返す。任意の演算用に `try_pipeline` を追加し、必須のパイプラインは既存の失敗時停止を維持する。
- M245-02　`engine/metal/src/dsv41/ds4_vision_metal.cpp` に独自の BF16 入力・FP32 累積の Metal 4 tensor ops を移植。`engine/metal/src/engine/msl/ds4_vision_mpp.metal` は説明のみ更新。現行の `engine_msl` で配布先を解決し、初回利用時に 64×64 と 128×64 の双方を `dv_bf16_gemm` と比較する。固定形状 M=135、N=90、K=100、ldc=96 で端数とパディングを検査し、非有限値や独自の誤差上限 `1e-3 + 1e-4 * abs(ref)` 超過時は標準演算に戻す。未対応、強制失敗、任意シェーダーの読込・コンパイル・生成失敗時も標準演算を選ぶ。旧転置 V の経路は公式の `dv_attn` が担当。`DS4_VISION_REF_GEMM` は現行の標準演算を選び、旧テスト専用の個別加算順序は再現しない。
- M245-03　`engine/metal/tests/test_metal_target_layout.py` を追加。ターゲットとオプションの一意性、DS4 ソースの実在と二重取り込み、ランタイムの条件分岐、配布用 MSL と両タイルの名称・呼び出しを検査する。Python がある場合は CTest にも登録する。

## コマンドと検証結果

以下はリポジトリルートからの確認手順。Python と Ruff は既存の検証用環境を使用した。

```powershell
git rev-parse HEAD MERGE_HEAD
git merge-base HEAD MERGE_HEAD
git diff --ignore-cr-at-eol --stat 464a7bde8 HEAD -- engine/metal
git diff --ignore-cr-at-eol --stat 233fe3b3d -- engine/metal
$py='C:/Dev/kv-proof-tools/reuse/v018/pytest-018/Scripts/python.exe'
uv run --offline --no-project --python $py python -B engine/metal/tests/test_metal_target_layout.py -v
& C:/Dev/kv-proof-tools/reuse/v018/pytest-018/Scripts/ruff.exe check --no-cache engine/metal/tests/test_metal_target_layout.py
git diff --check -- engine/metal
$v=(Get-Content -Encoding utf8 engine/metal/src/dsv41/ds4_vision_metal.cpp -Raw).Replace('#include "ds4_msl.h"','#include <string>' + [Environment]::NewLine + 'namespace strata::dsv41::metal_host { std::string engine_msl(const char*); }')
$v | & 'C:/Program Files/LLVM/bin/clang++.exe' -std=c++20 -fsyntax-only -ferror-limit=5 -Wall -Wextra -Wpedantic -Werror -Wno-deprecated-declarations -iquote engine/metal/include/metal_compat -Iengine/metal/include -Iengine/metal/src -x c++ -
```

- 静的4試験すべて合格、Ruff と差分空白検査は指摘なし。再実行でも同じ結果を得た。
- Clang 23.1.7 の C++20 ホスト構文検査は終了コード 0。Windows にない Mach-O 固有ヘッダーを読む `ds4_msl.h` のみ、標準入力上で探索関数の宣言に置換した。Windows 標準ヘッダーと互換ヘッダーの衝突を避けるため後者は `-iquote` に限定した。宣言先の実装とリンクは未検査。
- 追加の一時検査として CMake 3.31.6-msvc6 の `cmake -P` で構成の条件分岐と GLOB を実行した。コンパイラ設定、外部 include、SDK とターゲット生成を仮置きし、スクリプトモード用に CONFIGURE_DEPENDS を外し、登録名と直接のソースパスを検査した。DS4/Hy4 を順に OFF/OFF、ON/OFF、OFF/ON、ON/ON とした場合の検査対象は 61、64、72、75 件で重複と参照先欠落はいずれも0件。既定 CPU 量子化・比較試験なしで ggml 登録なし。件数はこの一時検査用の集計であり、実機の CMake 生成結果は未確認。

## 自己レビュー、残留リスクと次の推奨アクション

作業完了時の自己レビューを実施。`agent-self-review-evolution` が PC 上で見つからなかったため、差分・検査結果・未検証項目を手動で照合した。片側を一括採用すると旧版の重複または独自経路の欠落が残るため、現行の明示ソース一覧と対象別テストを採用。共通規約の変更は行っていない。

Windows では Apple SDK、Objective-C++、MSL、実機のメモリ寿命、数値・性能、TP、ggml 比較試験のビルドと実行を確認できない。Metal ドライバ実行時の失敗すべてから復帰できる保証はない。次は Apple Silicon で DS4/Hy4 切り替え、比較試験の有無、元の CPU プールを含む構成のビルドと CTest を行い、配布物から画像を処理して通常・`DS4_VISION_NO_MPP=1`・`DS4_VISION_FORCE_MPP_FAIL=1` の標準演算への切り替えと数値を照合する。
