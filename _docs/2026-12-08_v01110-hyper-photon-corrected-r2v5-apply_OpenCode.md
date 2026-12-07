# v0.11.10 HYPER-PHOTON corrected r2 v5 適用

日付: 2026-12-08 / 実装AI: OpenCode

## 概要

ユーザー指定の確定版配布パッケージ `strata_v01110_hyper_photon_corrected_r2_v5.zip` を、
フレッシュに再クローンした作業チェックアウト (main HEAD `7ba7e7fd4`) へ適用した。
適用は同梱の正統パッチ `strata_v01110_audited_to_corrected_r1.patch` を使用し、
r2 版差分 (3ファイル) は検証済み展開物から上書きした。

## 背景・要求

- 2026-12-07 の独立確認 (`_docs/2026-12-07_v01110-independent-review/`) が指摘した
  F1 (FP32 包絡の誤上界) / F2 (デプロイ失敗後の古いexe配布) / F3〜F5 対策を含む
  修正配布物を、再クローン直後のワークスペースへ反映するのが本作業の目的。
- ユーザーは「ZIPを再提供してから適用」を選択した。

## 前提・判断

- **ブロッカー記録**: 実装前必須文書 `C:\Users\downl\_docs\prompts\CLAUDE-FABLE-5.md` が
  正本パス・`C:\Users\downl\Downloads\CLAUDE-FABLE-5.md` のいずれにも存在しない
  (Download ジャンクション先 `H:\Evac-2026-11-28\...` が消失しているため読めない)。
  PC-wide AGENTS.md の規定に従い、ブロッカーとして本ログに記録し、
  より厳格な MILSPEC SOP 系 (Implementation Start Gate, Common Standard, Security) を
  適用して続行した。
- 選択 SOP: `SOP-Common-MILSPECLLMOps-Engineering-Standard.md`,
  `SOP-Implementation-Start-Gate.md`, `SOP-Security.md` (外部配布物の取り込みのため),
  言語SOPは該当なし (既存検証済みソースの適用であり新規実装なし)。
- ZIP SHA-256: `44C22CBDD33A22FDBE8839B2D262DFF923FA05EE5DF79D958AB3491618432CD0`
  (1,391,391 バイト, 2026-12-08 00:20 JST 取得)。
- 展開物 56/56 ファイルが temp の `v01110-corrected-r2` ツリーとバイト完全一致。
  内部 `SOURCE_MANIFEST.json` は 50/53 一致で、差分 3 ファイル
  (`deploy_strata_v01110.ps1`, `tests/hyper_photon/cuda_regression.cu`,
  `tests/hyper_photon/deploy_failure_injection.ps1`) は r1 マニフェスト以降の r2 改訂分。
- パッチ2種は併用禁止。`git apply --check` 成功した
  `audited_to_corrected_r1` のみを使用した。
- `deploy_strata_v01110.ps1` はリポジトリに存在しないためパッチから除外し、
  検証済み展開物から直接コピーした (r2 版, F2 対応済み)。
- r2 版テスト2ファイルは patch が追加する r1 版を v5 版で上書きした。
- `engine/src/core/expert_cache.cpp`, `engine/src/program/generate.cpp` は
  リポジトリ側が配布パッケージより新しい (Phase 1-3 のリポジトリ側作業分)。
  パッチは触らない設計なので維持し、上書きはしなかった。
- `hyper_photon_v3_primal_dual.hpp`, `tests/hyper_photon/hyper_photon_v5_int8_temporal_cuda.cu`
  は SOURCE_MANIFEST 未収録の残存ドラフトと判断し、リポジトリへ追加しなかった。

## 変更対象ファイル

修正 (7):
- `README.md` (タイトル 0.11.9 → v0.11.10 HYPER-PHOTON correction r1 + パッケージ注記, 本文は維持)
- `engine/include/strata/kernels/hyper_photon_spacetime.hpp` (F4 時間キャッシュ snapshot 検証)
- `engine/include/strata/kernels/photon_cstar_nckart.hpp`
- `engine/include/strata/kernels/photon_spectral_qmc.hpp` (F5 非直交基底包絡)
- `engine/include/strata/kernels/qsa_select.hpp`
- `engine/src/kernels/cuda/qsa_select.cu` (F1 外向き binary64 包絡, F3 auto API 基準経路回归)
- `engine/src/kernels/cuda/qsa_decode_attn.cu` (Value-Skip を opt-in へ)

新規追加 (12 パス):
- `HYPER_PHOTON_CORRECTIONS.md`, `PATCH_BASE_MANIFEST.json`
- `engine/include/strata/kernels/photon_cpu_bounds.hpp`
- `deploy_strata_v01110.ps1` (F2 対応版)
- `tests/hyper_photon/` (9 ファイル: 回帰テスト, CUDA harness, 失敗注入テスト, README)
- `validation/before_reference.log`, `validation/cpu_results.json`

検証成果物 (本ログ作業で生成):
- `validation/regression_results_local_2026-12-08.json`

## 実行コマンド

```sh
git apply --check --verbose strata_v01110_audited_to_corrected_r1.patch   # deploy除外前は想定どおり1エラー
git apply --exclude=deploy_strata_v01110.ps1 strata_v01110_audited_to_corrected_r1.p
atch
# deploy_strata_v01110.ps1, cuda_regression.cu, deploy_failure_injection.ps1 を検証済み展開物からコピー
py -3.12 tests/hyper_photon/run_regressions.py --cxx "C:\Program Files\LLVM\bin\clang++.exe" --powershell --output validation/regression_results_local_2026-12-08.json
```

## テスト・検証結果

- `run_regressions.py` exit 0, `requested_suites_passed: true`, `sources_unchanged_during_run: true`
  - adversarial_reference: passed (独立API比較)
  - cpu_regression: passed (CPU数値・Top-K回帰)
  - cuda_host_regression: passed (CUDA scalar helper のホスト検証)
  - deploy_value_skip_ieee: passed (IEEE Value-Skip契約)
  - windows_deployment: passed (deploy_failure_injection.ps1, 19シナリオ)
  - コンパイラ: clang 22.1.8 (MSVCターゲット, `-frounding-math -ffp-contract=off` 使用可)
- 展開物とリポジトリの内容一致: 47/56 (改行正規化後)。残りは意図した除外 (メタ4,
  ドラフト2) とリポジトリ側が新しい2ファイル (`expert_cache.cpp`, `generate.cpp`)。
- 初回実行時 `windows_deployment` のみ失敗 (pwsh の `PSModulePath` 継承により
  Windows PowerShell 5.1 の `Get-FileHash` 自動読み込みが破綻)。環境変数を
  5.1 既定に明示設定して再実行し pass。ランナーやテスト本体は変更していない。
- 保留された検証: CUDA device harness (--cuda sm_86/sm_120), 全エンジンビルド
  (`python tools/check` の CPU CMake プリセット含む), 実機速度測定。

## 残留リスク

- CUDA 実機ビルド・GPU 実行は未実施。F1 包絡の GPU 上での実効性は未確認。
- `expert_cache.cpp` / `generate.cpp` はパッケージの想定 base より新しいため、
  将来の累積パッチ (`corrected_r1`) を直接適用する場合は適合確認が必要。
- 作業ツリーは未コミット。レビュー後にコミットすること。

## 追記 (2026-12-08, ユーザー指示により実施)

- **ドラフト2ファイルの追加**: ユーザー指示により、SOURCE_MANIFEST 未収録の
  `engine/include/strata/kernels/hyper_photon_v3_primal_dual.hpp` (自己完結, `#pragma once`) と
  `tests/hyper_photon/hyper_photon_v5_int8_temporal_cuda.cu` (standalone, `main()` あり)
  を検証済みZIP展開物からリポジトリへ追加した。両ファイルとも他ソースから参照されない
  独立ドラフトであり、既存ビルド構成 (engine/CMakeLists.txt は明示的リスト管理,
  tests/ は CMake 管理外) に影響しない。
- **CUDA 実機検証 (sm_86)**: CUDA 13.5 + MSVC 14.44 ホストで device harness を
  ビルド・実行し PASS。`validation/regression_results_cuda_sm86_2026-12-08.json`
  (RTX 3080, F1 反例 subset rounding score=0.25 は LB=0/UB=3.5 で棄却拒否→全評価,
  実 production CUDA kernels との exact IDs / surviving score bits 一致,
  CUDA Graph capture/replay 含む)。
- **CUDA 実機検証 (sm_120)**: 初回はシステムリソース不足 (WinError 1450,
  Commit 74.9/75.9 GiB) でレポート書き込みに失敗。原因は vmmemWSL (24 GiB commit) と
  strata-gsq-iq3s モデルサーバー (21.5 GiB commit)。WSL シャットダウンは
  qwen4-build 内の実行中タスク (cuda-toolkit-13-5 インストールとモデルコピー) を
  保護するため中止し、メモリ自然回復 (Commit 58.4/71.9 GiB) を確認して再実行した。
  2回目も device 0 が CUDA 既定順序 (FASTEST_FIRST) で RTX 3080 になり起動失敗。
  `CUDA_DEVICE_ORDER=PCI_BUS_ID` + `CUDA_VISIBLE_DEVICES=0` で 5060 Ti を明示して
  3回目に PASS。`validation/regression_results_cuda_sm120_2026-12-08.json`
  (RTX 5060 Ti, F1 反例は sm_86 同様に棄却拒否, CUDA Graph 含む全項目合格)。
- **ドラフト v5 harness のビルド・実行** (ユーザー指示の再ビルド):
  `tests/hyper_photon/hyper_photon_v5_int8_temporal_cuda.cu` を nvcc で
  sm_120 / sm_86 の両方にビルド (exit 0)。sm_120 バイナリを RTX 5060 Ti で実行し、
  1M-Token ベンチマークが全ステップ `Exact=OK`、K=64 (256 tok) 平均 1.63x、
  K=512 (2048 tok) 平均 1.34x の高速化を確認。sm_86 バイナリもビルド成功。
  この数値は合成入力のドラフト計測であり製品速度測定ではない。
- **ドラフト .hpp の構文検証**:
  `hyper_photon_v3_primal_dual.hpp` を clang 22.1.8 / C++17 / 回帰スイート同一フラグ
  (`-frounding-math -ffp-contract=off`) でコンパイル・リンク・実行し exit 0。
- 作業ツリーは引き続き未コミット。

## 次の推奨アクション

1. レビュー後、単一目的のコミットとして確定
   (例: `fix(engine): apply HYPER-PHOTON corrected r2 v5 - outward binary64 envelopes, temporal snapshot validation, opt-in value-skip, F2-safe deploy script`)。
2. `sm_120` device harness の再実行 (リソース解放後)。
3. `python tools/check` 全ステップを実行 (マージ前の必須条件)。
4. 実機速度・メモリ測定 (同一モデル・コンテキスト・KV形式)。
