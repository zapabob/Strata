# 実装ログ: エキスパートキャッシュ OOM 対策パッチ準備 (未コミット)

- 日付: 2026-12-07
- 実装 AI: OpenCode (subagent)
- 状態: **パッチ準備のみ。コミットなし。ビルド未実施 (cmake/ninja 不使用、マシン過負荷防止)**
- パッチファイル: `C:\Users\downl\AppData\Local\Temp\opencode\engine-oom-mitigations.diff`
  (3 ファイル、79 挿入 / 10 削除、`git apply --check` 済)

## 概要

エキスパートキャッシュの OOM 分析で出た設計推奨 4 項目のコード変更を準備した。
対象は `engine/src/program/generate.cpp` (レイヤースプリットのステージパス) と
`engine/src/core/expert_cache.cpp` + `engine/include/strata/core/expert_cache.hpp` (NVML 公開ラッパ)。

## 背景・要求

- Windows WDDM では `cudaMemGetInfo` が自プロセス分しか数えず、ステージパスのキャッシュが
  実際の空きを超えてサイズ化されることがある (auto パスは `device_free_bytes()` で既に対処済み)。
- ステージパスの失敗リトライは固定 9/10×3 で、他プロセスが半分 VRAM を握るカードを
  3 回のリトライでは離脱できない。ログにも NVML 値 / Windows コミット残が出ない。
- `--expert-profile` 併用時、`--expert-cache 0` (明示) が auto に書き換わり、
  ユーザーが「オフ」を指定したカードが自動で再充填される。

## 前提・判断

- `nvml_device_free` は expert_cache.cpp の匿名名前空間内のため generate.cpp から直接呼べない →
  `strata::core::nvml_device_free_bytes(size_t&)` を公開ラッパとして新設。
  非 Windows / HIP / Metal / SYCL / nvml.dll 無しでは `false` を返すだけ (呼び出し側に #if 不要)。
- NVML シードは「失敗後の最初のリトライのみ」に限定。初回オープン成功時は何も変わらない
  (既存 #841 コメントの保証を維持)。
- シードの予算は `min(room, nvml_free - keep_out)`、`keep_out = cuda_free - room`
  (stage_room が CUDA 値から差し引いた keep-out を NVML 値に対しても保持)。
  NVML ≥ CUDA (他プロセスの占有なし、失敗原因はコミット/断片化) の場合はシードせず 1/2 刻みにフォールバック。
- `--expert-cache` が「明示 0」か「未指定 (既定 0)」かの区別のため `Options::expert_cache_given` を新設
  (既存 `vram_reserve_given` と同じ命名パターン)。未指定時の profile→auto は issue #46 の挙動を維持。
- ヘルプテキストは触らない (config snapshot チェックに影響する可能性を回避)。

## 変更対象ファイル

1. `engine/include/strata/core/expert_cache.hpp` — `nvml_device_free_bytes` 宣言 (+5)
2. `engine/src/core/expert_cache.cpp` — 公開ラッパ実装。`STRATA_EC_NVML_FREE` (Windows CUDA のみ定義) で
   内部 `nvml_device_free` に委譲、それ以外は `false` (+10)
3. `engine/src/program/generate.cpp` (+64 net)
   - `Options` に `expert_cache_given` (924 行目付近)、パーサで設定 (4123)
   - 6932: `--expert-cache 0` 明示時は auto 化しない (`&& !o.expert_cache_given`)
   - stage_room (7069-): 生 `cudaMemGetInfo` を `device_free_bytes()` に置換
   - ステージリトライループ (10045-10098): 失敗ログに Windows コミット残 + NVML フリー値を追加
     (auto パス 9744-9751 と対称)、初回リトライの NVML シード、以後 1/2 刻み
     (最大リトライ回数 3 と `attempt >= 3` の停止条件は不変)

## 実行コマンド

- `git diff -- <3 files> | Out-File ...engine-oom-mitigations.diff` (パッチ生成)
- `git apply --check <patch>` → OK (stash push → check → stash pop で検証、作業ツリーは編集済みのまま維持)

## テスト・検証結果

- ビルドは方針により未実施。コードレベルの二重確認:
  - `device_free_bytes()` (expert_cache.hpp:81) / `slot_stride(int64_t, int64_t)` (hpp:136, static) /
    `slot_guard` (generate.cpp:5557, int64_t) / `nib::slot_bytes(int64_t)` (uint64_t) とシグネチャ整合。
  - ステージループ内の `room` (9986, int64_t) / `used` (10028, sized の総ストライド bytes) / `lay` (9978) は
    すべてスコープ内。`why` 名前衝突なし (vram-elastic の `why` は 9673 でスコープアウト)。
  - `MEMORYSTATUSEX` / `GlobalMemoryStatusEx` は auto パス (9746-9750) と同一パターン → 同一 TU で既に実績あり。
  - primary の profile 充填は全体が `if (o.expert_cache > 0)` 内 (9805) → 明示 0 で xcache 未オープンでも安全。
  - `--expert-cache 0` を使う既存テストなし (engine/tests を grep)。SYCL ツリーは engine/include を参照せず
    自前の expert_cache.cpp/hpp を持つため影響なし。
- 論理検証 (数値例): sized=1000 スロット、他プロセスが 5% 占有 → 初回リトライ keep≈950 (NVML シード)、
  以後 1/2。NVML 応答なし → keep=500 → 250 → 125。旧: 900 → 810 → 729。

## 残留リスク

1. **未ビルド**: 論理確認のみ。MSVC の警告レベル次第で到達不能箇所や名前衝突警告が出る可能性は低いがゼロではない。
2. **項目4は既定フローを変える**: `--expert-profile P --expert-cache 0` が「auto」→「キャッシュ無し」に変わる
   (意図した変更)。ヒット率が下がり速度は落ちるが OOM は起きない方向。
3. **項目1のログ変化**: stage_room のクエリ失敗時、旧来のデバイス番号付き 1 行がなくなり
   device_free_bytes 内の「種類ごと 1 回」メッセージに置き換わる (デバイス番号は出ない)。
4. **NVML シードは失敗後のみ**: 初回オープン前に NVML を使った事前縮小はしていない (既定フロー保護のため)。
5. ヘルプ文未更新: `--expert-cache 0` の「明示時は無効」という意味はコメントのみ。ヘルプ更新は config
   snapshot 影響を確認してから。

## 次の推奨アクション

1. 親セッションでパッチをレビュー後、`git apply` して 5 ジョブ (`CARGO_BUILD_JOBS=5` 等) でビルド検証。
2. `STRATA_TEST_CACHE_FAIL` は auto パス専用のため、ステージ側リトライの実機検証は
   Windows + レイヤースプリット + 別プロセス VRAM 占有 (例: 画像エンコーダ) での実走が必要。
3. `--expert-cache 0` 明示時の起動ログ (キャッシュ無し) が分かる文言追加は別 PR で検討。
