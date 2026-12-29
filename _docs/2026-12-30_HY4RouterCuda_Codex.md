# HY4 の MTP ルーターと CUDA 13.5 の呼び出し

## 背景と要件

HY4-01。Windows x64 版 Strata 0.20.0 の統合エンジンで、従来の MTP の経路選択条件を保つ。CUDA 13.5.79 の Q4 Lite ビルドで `hy4_gpu.h:121` の引数不足が発生し、`hy4_mtp.hip.h:417` が呼出元と特定された。Flash Next も同じ翻訳単位を使う。過去に発生したコンパイラプロセスの異常終了とは区別し、コンパイルエラーを自動再試行の対象に加えない。

## 修正と根拠

`engine/src/hy4flash/run/hy4_kernels.hip.h` の `k_router_topk_w32` には既定引数がある。CUDA の `gpu_launch` は関数ポインター経由で呼ぶため、宣言側の既定引数が引き継がれない。MTP は 10 引数のうち 8 個、同ディレクトリの Wave 2 テストは 6 個しか渡していなかった。以下の呼出元を既定値が明示される形に揃えた。

- `hy4_mtp.hip.h` で事前バイアスを 0.0f、常駐情報を null に指定。
- `test_hy41_hip_wave2.hip.cpp` でも同じ指定。書込み・記録先の両ポインターも null で渡す。
- 既に 10 引数を渡す本体のグラフや選択ロジック、カーネル本体、既定値、他の GPU の計算方式は変更しない。

## 実行・検証・残留リスク

- 再現条件は `cmake -S engine --preset cuda-compile`、`STRATA_UNIFIED_FAMILIES=ON`、sm_86 と sm_120。未修正版のローカル証跡は b65q/hakua-compile-1.log、同条件の実行スクリプトは vfc19/job-nat65q/do.ps1。
- `python -B -m pytest -q -p no:cacheprovider --tb=short tests/terminal/test_hy4_build_lines_0225.py -vv` を terminal から実行。4 件、サブテスト 2 件が通過。追加試験は該当する 2 つの呼出元と宣言の末尾 4 引数を照合する。Ruff と `git diff --check` も通過。証跡は vfc19/upstream52/hy79t.log と job-hy79t/out.log。
- QA 再点検。コンパイル失敗を契機に同一シンボルの呼出元を横断確認。汎用ランチャーに特殊扱いを足す案、機能を無効化する案、不完全なビルドを再利用する案は採用しない。ソース照合のみでは実行時の数値や性能を判定できないため、CUDA 本ビルド、配布物照合、実機試験の結果は配布の実装記録に分ける。
