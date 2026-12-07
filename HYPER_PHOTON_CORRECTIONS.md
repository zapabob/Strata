# HYPER-PHOTON v0.11.10 correction r1

確認日: 2026-12-07（日本時間）

これは提供済み `strata_v01110_hyper_photon_final_audited.zip` に対する修正ソースの配布物です。完全なStrataリポジトリ、Windows実行ファイル、公開済みの製品リリースではありません。CUDA 13.5での実ビルド、GPU実行、Windows PowerShellでのスクリプト実行は、この環境では実施していません。

入力ZIPのSHA-256:

`8dd862d84c992930d5b74a19e5e9feeb49b09f8cf87869b7866bda814622f7b1`

入力パッチのSHA-256:

`7c7e9bf09fe89fa41846f1dc8b2ad50d44b3975514bbc79f48e1e474fcead078`

## 修正した問題

| 問題 | 対応 |
| --- | --- |
| 桁落ちによる過小な上界・過大な下界 | 幾何学的な内積を外向きのbinary64区間で包み、絶対積和に基づくFP32基準スコアの誤差を加算 |
| 部分集合クエリのFP32加算による情報消失 | CUDAの部分集合係数を外向き区間として加算し、係数の丸めを包絡 |
| `norm2 - axis_dot^2` のInf−Inf | CPUカプセルの直交残差を直接構成し、スケーリング付きノルムで評価。軸と残差が完全に直交しない誤差も加算 |
| 大スコアで消える固定許容幅 | 誤差を含む上界・下界を使い、厳密な `upper < cutoff` のときだけ棄却。同点は残す |
| CUDAのInf/NaNしきい値によるL1全滅 | 有限かつ正のしきい値だけを使用。非有限のしきい値は棄却を無効化 |
| `active_blocks < n_bid` の未初期化参照 | PHOTONではhintに依存せず割当済み範囲を起動。各queryのdevice stepsで有効範囲を限定 |
| RNの半径・ノルム | CUDA側を明示的な外向きbinary64演算と外向きfloat変換へ変更 |
| 追加・変更されたキーと古い時間キャッシュ | CPUでは個数・内容のsnapshot照合を行い、追記・縮小・同一アドレスの変更を再構築／全評価で処理 |
| 非直交なスペクトル基底 | 直交性を仮定した残差差し引きを廃止し、明示的な再構成残差を包絡 |
| GPU単位の共有scratch | self-managed auto APIは安全にfalseを返して基準経路へ戻す。caller-owned state/work APIは維持 |
| ゼロ重みと非有限V | 通常ビルドでは元のFMAを実行。有限KV前提のValue-Skipは明示的なコンパイラ定義によるopt-in |
| 適用・ビルド失敗後の配布継続 | native終了コード確認、隔離worktree、新規build directory、成果物hash確認。自動commit/push/tag/releaseを削除 |

## 保証の対象と数値設計

比較対象は、各実装で元から使用していたFP32スコア関数と、その同点ID順序です。実数のReLU和だけを計算した値や、別の総和順序を使うCPU実装とCUDA実装を無条件に同一視しません。

CUDAの元の1ヘッドの内積は、lane内4成分と5段のXOR reductionです。積から結果まで最大9段、4ヘッドの加算を含め最大13段として、`gamma_13 = 13u / (1 - 13u)`, `u = 2^-24` と絶対積和を使います。FTZで消える中間結果の寄与には絶対誤差項を追加します。subnormal入力、非有限入力、FP32の中間オーバーフローを排除できない絶対積和では、`LB=0, UB=+Inf` として候補を残します。これは全探索へ戻るための値で、InfやNaNをゼロの不確かさと解釈しません。

CPUは逐次FP32内積に対する誤差を評価します。IEEE binary32/binary64、round-to-nearest、gradual underflow、unsafe reassociationなしを前提とし、対応しない浮動小数点環境では幾何学的な枝刈りを使用しません。基準スコアは入力の有限性にかかわらず元の `if (dot > 0)` の方針を保ちます。

CPUのC*包絡は、近似固有対を正確な固有対と仮定しません。任意の非負重みと軸から `A = sum_j w_j u_j u_j^T` を作り、中心化Gram行列との残差 `R = G - A` を直接区間評価します。`q^T G q <= sum_j w_j (u_j^T q)^2 + ||R||_F ||q||^2` を使うため、固有ベクトルの直交性に依存せず、Ball・Boxとの交差を維持できます。

時間方向の包絡には、実数上のLipschitz変位だけでなく、前回と今回のFP32スコア誤差の両方を加えます。同一queryの再使用でも、キーの内容が変わっていればキャッシュを破棄します。

CUDAの `STRATA_PHOTON_ROUTER_EPS` が正の場合に使われるmidpoint routerは、引き続き明示的な近似モードです。Exact選択を比較する場合は `STRATA_PHOTON_ROUTER_EPS=0` を使います。

## 性能・互換性に関する変更

- CUDA上界のbinary64演算は、従来のFP32マージンより計算量が増えます。RTX 3080／5060 Tiでの速度は未測定です。
- 大きな桁落ちやオーバーフローの可能性がある入力では、包絡が広がり、枝刈り率が下がります。通常の分離された入力で枝刈りが動作することも回帰テストで確認します。
- CPU snapshot検証はキー全体を読みます。`l1_temporal_zero_read_pruned` は検証後に省略した空間・L0評価のグループ数であり、処理全体のメモリ読み込みゼロを表しません。
- CPU snapshotはキーのコピー分のメモリを追加使用します。C*のGram残差認証にはグループごとに `O(D^2 * (count + rank))` の構築計算が必要です。
- CStarの `out_avg_slack` はグループのスコア区間幅の平均を返します。従来のヘッド別の幾何誤差平均と、そのまま数値比較してはいけません。
- CPUカプセル・C*・スペクトル参照部品を、新たにCUDA本番経路へ接続する変更は含みません。
- self-managed auto APIは基準経路へ戻ります。Q4のcaller-owned state/work経路は残します。同時実行streamでwork bufferを共有してはいけません。
- Value-Skipの既定無効化は非有限Vとゼロの符号を含む元の演算を保ちます。opt-inの詳細は [deploy_README.md](tests/hyper_photon/deploy_README.md) を参照してください。

## 回帰テスト

まとめてCPUテストを実行するコマンド:

```sh
python3 tests/hyper_photon/run_regressions.py --output regression_results.json
```

実行結果は同梱の `validation/cpu_results.json` に記録しています。凍結したソースに対する最終実行は4/4スイート成功で、実行中にソースhashが変わらなかったことも確認しました。未実施のCUDA・Windows・全体ビルドは `not_run` として残しています。テストの成功を全入力の機械証明や実機性能測定として表現しません。

| 実行した試験 | 結果 |
| --- | --- |
| 独立API比較 | 42 checks、0 failures |
| CPU数値・Top-K回帰 | 1,047 checks、0 failures |
| CUDA scalar helperのCPU検証 | 成功。128 stress groups、FMA/FTZモデル、DoSA prefix判定を含む |
| IEEE Value-Skip契約 | 12 checks、0 failures |

通常の分離した128-key fixtureでは、カプセル・CStar・スペクトルの各選択が正しいIDを維持しつつ16キーだけをL0スコアリングしました。同じqueryの再使用では7グループの時間枝刈りも動作しました。これは合成入力の機能確認であり、速度測定ではありません。

独立したAPI比較テストは、元のヘッダーに対して42チェック中16不一致を再現し、同じテストを修正版に実行して不一致が0になりました。元版のログを `validation/before_reference.log` に保存しています。桁落ちのカプセル例では、標的の2点に加え、queryに直交する方向へ広がるグループ点を明記しています。非負のカプセル同点例では、queryの第3成分が0であることを使い、キーの第3成分を512、ID 2とID 3だけ0/1024にすることで純粋な第3軸の広がりを再現しています。

主な収録内容:

- 提示された桁落ちの上界・下界例、128キー／Top-16、時間キャッシュ再使用。
- `1e20`のqueryで内積は有限、二乗ノルムはオーバーフローする例。
- 全成分非負の大スコア同点と最小IDの保持。
- 前回監査の部分集合クエリ丸めによる `score=0.25` の例。
- seed 19のスペクトル反例。固定binary32ビット列を保存し、乱数ライブラリ差に依存しない形で使用。
- キー追記・同一アドレス変更、時間query列、非有限値、FP32中間オーバーフロー。
- 実際のCUDAソースから取り出したscalar helperのCPU検証。FMA／FTZのモデル比較。
- IEEE Value-Skip契約テスト。

CUDA側には、実際のbaseline・radix・PHOTON kernelsを抽出して使うdevice harnessも同梱します。部分配布にないshape/step定義は小さなtest fixtureで補うため、全エンジンのABI／ビルド検証の代わりにはなりません。詳細は [cuda_README.md](tests/hyper_photon/cuda_README.md) を参照してください。

CUDAの1構成を実行する場合:

```sh
python3 tests/hyper_photon/run_regressions.py --cuda --cuda-arch sm_86 --output cuda_sm86_results.json
```

Windows PowerShellの失敗注入テスト:

```powershell
powershell.exe -NoProfile -File tests\hyper_photon\deploy_failure_injection.ps1
```

Windowsの19シナリオは、Git/CMakeのダブルと一時ファイルを使います。実際のユーザー環境をビルド・インストール・公開するテストではありません。

## パッチの使い分け

ZIPには変更対象ソース、新規ヘルパー、回帰テスト、説明、検証記録と、次の2種類のパッチを含めます。

- `strata_pc_math_evolve_opt_corrected_r1.patch`: 最初の配布パッチの変更前ファイル群を基準とする累積差分。元の34ファイルの変更を含みます。
- `strata_v01110_audited_to_corrected_r1.patch`: 提供済みの監査済みパッケージを適用した状態からの追加修正差分。

両方を順番に適用してはいけません。現在の作業ツリーに合う方を `git apply --check --index` で確認して使います。元の配布に完全なbase commit指定がないため、ローカルに再構成したsnapshot IDを上流コミットだと扱わず、対象ファイルのblob/内容hashで基準を記録します。

デプロイスクリプトの新しい呼び方・変更点は [deploy_README.md](tests/hyper_photon/deploy_README.md) に記載しています。既定ではレビュー用ビルドまでで止まり、インストールは明示的な `-Install` と宛先・manifest項目の指定が必要です。

## 実機で残る確認

1. 完全な対応リポジトリへパッチを適用し、CUDA 13.5の実際の製品設定でビルド。
2. sm_86／sm_120でdevice harnessと、全エンジンの基準Top-K比較を実行。
3. `nq >= 2`、非整列行幅、active_blocksの小さなhint、末尾・同点・保護グループ、Inf/NaNしきい値、CUDA Graph capture/replayを確認。
4. caller-owned bufferの寿命と複数streamの同時使用を全エンジン側で確認。
5. Windowsの失敗注入テストを実行し、その後、レビュー用ビルドを確認。
6. 同じモデル・コンテキスト・KV形式・コンパイル設定で速度とメモリを測定。

## 数値仕様の一次資料

- NVIDIA CUDA Floating Point / IEEE 754: https://docs.nvidia.com/cuda/archive/13.2.0/floating-point/index.html
- CUDA type casting intrinsics: https://docs.nvidia.com/cuda/cuda-math-api/cuda_math_api/group__CUDA__MATH__INTRINSIC__CAST.html
- CUDA double precision intrinsics: https://docs.nvidia.com/cuda/archive/11.5.1/cuda-math-api/group__CUDA__MATH__INTRINSIC__DOUBLE.html
- PowerShell native error handling: https://learn.microsoft.com/en-us/powershell/module/microsoft.powershell.core/about/about_error_handling
