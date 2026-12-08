# Hakua / Strata 0.11.10

> この翻訳は概要です。変更点の全文は [英語版 README](README.md) をご覧ください。

Hakua は Windows 向けの [Strata](https://github.com/Niko1221/Strata) フォークです。対応するローカルモデルでチャット、ファイル分析、エージェント作業ができます。デスクトップアプリと Terminal はモデルライブラリを共有し、メモリ文書をエージェントが読むタイミングは利用者が選べます。

[配布ファイル](https://github.com/zapabob/Strata/releases/tag/v0.11.10) · [English](README.md) · [简体中文](README.zh-CN.md) · [Deutsch](README.de.md) · [Français](README.fr.md) · [Español](README.es.md) · [Português](README.pt-BR.md) · [Polski](README.pl.md)

## 0.11.10 の変更点

上流 0.2.29 をフォーク独自の片方向マージドライバーで取り込みました（10,132 ファイル書き込み、バイナリ競合 3 件はフォーク側を保持）。エンジン ソースは 0.1.77 です。取り込みで欠落したフォーク機能（`check_qwen4` の起動フィールド、Loop 制御、`qwen4_family` エンジン ゲート、startGuard、provider metrics、ストリーミング分割器、q38/ergo サブディレクトリの CMake ブロック）は、マージ後に生存確認の上で復元しました。ドラフターの `df2_gemm` はフォークの TC ゲート内で上流の prefer_tc 契約に追従しています。

全エンジンに v10.1 zero-CE カーネル セットと hyper-photon sidecar v5.4 を同梱しました（QSA select 進化版、q4lite カーネル族、Higham FP32 FWHT 前進誤差証明書付きの厳密双基底上界、HP5-CE-4 カウンター例ガード）。**接線状態の正直な記録**: sidecar の検索スタック（双基底上界、FWHT 証明書、128 次元 in-register FWHT カーネル）はスタンドアロン harness でのみ検証されており、サービング経路には未接線です（photon ヘッダー 5 種のいずれも engine ソースから include されていません）。1M-token temporal ベンチをリリース機（RTX 5060 Ti、intake 統合ツリー）で再実行した結果、**全ステップで Exact=OK を再確認**した一方、r2v5 apply ログ記録のドラフト段階高速化値（K=64 で 1.63x、K=512 で 1.34x）は**非再現**（修正済み zero-CE 経路は brute 比較の 0.11-0.12x、temporal 剪定と L0 圧縮は不作動）でした。sidecar は研究コンポーネントであり、双基底の利点が発現する int8 量子化回転キーのサービング統合は今後の作業です。一方、**健全性は機械検証済み**です: top-K 剪定の偽陰性ゼロ保証は Lean 4 で形式証明されており（[`tests/hyper_photon/lean/HyperPhotonTheory.lean`](tests/hyper_photon/lean/HyperPhotonTheory.lean)、v16・2,564 行・純粋 Lean 4 `Init` のみ・Mathlib/sorry/公理ゼロ）、本機の Lean 4.36.0 で 15.3 秒・exit 0・出力ゼロを確認しました。master 定理は FP32 ULP グリッド丸め則、厳密 top-K 健全性、FTZ/非正規化数フロア η と具体的な非空虚性証人、そして端末の `temporal_cache_pruning_sound` を網羅します。さらに**リニア + スパース + 光円錐を統合した light-cone QSA decode**（`tests/hyper_photon/lightcone/`、CUDA-Graph 対応の L2 光円錐 + 厳密 sparse top-K エンジン）を研究スタックに追加し、その拡張理論 [`HyperPhotonTheory_v26.lean`](tests/hyper_photon/lean/HyperPhotonTheory_v26.lean)（3,410 行・19.2 秒で検証合格）が L2 光円錐多頭剪定、isotropic capsule プリフィルター、tropical ReLU 符号付き残差、厳密 top-K 不変性、GDN 75% + QSA 25% ハイブリッド層厳密性を証明しています。131K ベンチは v1 の実装バグ 3 点（緩すぎる L2 下界由来の閾値で剪定不発 / dense 側の top-K が計測外 CPU だった不公平比較 / PTX JIT 起動失敗の黙認）を v2 で修正 — 上位 16 L1 グループ（131K の 0.78%）の厳密 FP32 評価による Cauchy 緩みゼロの種閾値、warp-shuffle binary-lifting top-K、両側同一 GPU top-K の CUDA Graph 計測、両カード ネイティブ fatbin + デバイス CLI。v2.1 の apples-to-apples 実測（末尾 7 キー FLT_MAX オーバーフローの Inf 根本原因を修正: FP32 の 1/cnt 丸め → FP64 除算 + クランプ + 非有限 fail-open ガード + クエリ ノルムの __double2float_ru 化）— **形式保証の点と経験的点を明示分離**: **alpha = 1.0（Lean v26 形式証明済みの厳密設定）では Recall@64 = 100.00%・Exact = 16/16・L0 = 43.3%、実測倍率は RTX 3080 で 1.53x（1.875 vs 2.878 ms/step）、RTX 5060 Ti で 1.46x（0.933 vs 1.362 ms/step）**。**alpha = 0.3（本ワークロードで Exact = 16/16 を実測した経験的 Pareto 点、形式保証はこの点にまでは及ばない）では RTX 3080 で 2.62x（1.097 vs 2.878 ms/step）、RTX 5060 Ti で 2.10x（0.649 vs 1.362 ms/step）**。光円錐剪定は設計どおり作動（L0 保持は alpha 低下とともに 43.3% → 3.4% へ — L2 キャッシュ 5 MB の 3080 は L0 ゼロリード剪定の恩恵が大きく、32 MB の 5060 Ti より伸びる）。
**v2.2 の強い Dense 基準線による検証で速度の主張は覆りました**: 同一マルチブロック 2 段階 top-K を持つ warp-coalesced float4 Dense（公正な基準線）に対し、5 回 A/B/A+B テストで A（強い Dense）は RTX 3080 で 0.139 ± 0.005 ms/step、RTX 5060 Ti で 0.097 ± 0.012、B（light-cone の最良 alpha=0.3）は 0.223 ± 0.002 と 0.145 ± 0.014 — **両カード全 alpha で強い Dense が有意に高速**（対応あり t: すべて p < 0.001、n=5 の Wilcoxon 両側最小値は 0.0625）。正確性の証拠（全 alpha で Recall@64 = 100.00%、Exact = 16/16）は維持されており、light-cone の速度上の根拠は実 131K+ サービングの DRAM/NVMe ゼロリード領域にあり、この L2 常駐マイクロ ベンチはその領域を測定していません。

実測値について: 以下の性能数値はすべて intake マージ前のツリー（engine 0.1.75.0、Q4_K_M モデル）での実測です。クリーン状態の prefill 1,003.9 tok/s、decode 117.21 / 57.04 tok/s、エキスパート常駐 98.4% は単発リクエストの直接計測で、標準スイートではありません。ツリーにコミットされた標準スイートの実行はモック エンジン相手のため、その TTFT 数値はハーネス レイテンシのみを表します。パゴダの inkling エンジン試行は 4 回とも init 失敗（出力 0）、ペリカンの正式ベンチはコードベースに存在しません。

## 0.11.2 の変更点

公式 Strata 0.2.25 に追従し、Ling-3.2-Air のモデル選択とサービング API を取り込みました。画像入力、思考のオン・オフ、任意の MTP ドラフトを選べます。Ling には専用エンジンとモデルが必要で、画像入力には対応するビジョンファイルも必要です。GUI には稼働中のエンジンが報告する実効コンテキスト上限が表示されます。

Hakua では、対応するローカル GGUF の直接読み込み、チャット単位のモデル選択、GPU の役割指定、ターンごとの Agent メモリ参照許可を引き続き使えます。Qwen3.6 の層別メタデータを含む GGUF の読み込みに対応し、Inkling では適応配置と SSD 上のエキスパート保存を維持しています。[Ergo](docs/ERGO_12GB_VRAM.md) は明示的に有効化するソースビルドです。

デスクトップと Terminal に Hakua Memory 0.4.0 を同梱しました。既存のプロファイルは同じメモリストアを使います。対応バックエンドでノートを参照するか、生成した要約を保存するかは、ターンごとに個別に選べます。

BasinKV を Windows CUDA SM120a 向けの実験機能として選べます。対象は対応する Qwen3.6 系のローカル GGUF です。全注意層の KV キャッシュの一部を GPU に置き、長い履歴はシステム RAM に保存します。[BasinKV の導入方法](docs/BASINKV.md)

## Windows での導入・上書き更新

1. 実行中のリクエストが終わったら、タスクトレイから Strata を終了します。
2. x64 インストーラーをダウンロードし、配布ページの `SHA256SUMS.txt` と照合します。
3. 普段の Windows アカウントでセットアップを実行します。既存のユーザー単位のアプリが更新され、同じプロファイルとモデルの保存先を使います。再起動後は「設定」→「このアプリについて」でバージョンを確認できます。
4. 必要に応じて、モデルと GPU に合うエンジンコンポーネントを追加します。[導入ガイド](docs/HAKUA_INSTALL.md) にオフライン導入とエンジンの選び方があります。モデルの重みは各配布元から取得してください。

アプリと Terminal 0.11.10 · Control 0.8.0 · CUDA エンジン 0.1.77。配布内容と検証範囲は [リリース記録](docs/HAKUA_RELEASE.md)、コマンド操作は [Terminal ガイド](docs/TERMINAL.md) をご覧ください。

Strata、DeepSeek Harness、[RustXNG](https://github.com/RustXNG/RustXNG) の開発者に感謝します。ソースは [MIT ライセンス](LICENSE) です。各モデルと付属コンポーネントにはそれぞれの条件が適用されます。
