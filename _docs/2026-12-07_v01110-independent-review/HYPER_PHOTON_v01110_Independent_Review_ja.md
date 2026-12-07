# HYPER-PHOTON v0.11.10 提供パッケージの独立確認

確認日：2026年12月7日（日本時間）  
対象：ユーザーが最新確定版として指定したGoogle Drive上のZIPと単体パッチ

## 判定

報告された7件の修正がソースに反映されたことと、配布物の内部整合性を確認した。一方、CUDAの部分集合上界を過小評価する具体的なFP32反例と、ビルド失敗後に古い実行ファイルを配布・公開し得るデプロイスクリプトの問題が残る。したがって「7件の対策反映済み」と「全入力Exact保証済み・実機CUDA検証完了」は区別する必要がある。

この確認では提供ソースを変更していない。元ZIP、元パッチ、ユーザーPC、GitHub、Google Driveの内容は変更していない。PowerShellデプロイは実行していない。CUDAコンパイラ、HIPコンパイラ、GPUランタイム実行環境はなく、GPUでのビルド・実行・Graph再生・メモリ検査は未実施。CPUでは数値式の再現と、提供された2つのC++ヘッダーの実コンパイル・実行を行った。

## 1. 入力の固定と整合確認

| 入力 | バイト数 | SHA-256 |
| --- | ---: | --- |
| strata_v01110_hyper_photon_final_audited.zip | 1,175,757 | 8dd862d84c992930d5b74a19e5e9feeb49b09f8cf87869b7866bda814622f7b1 |
| strata_pc_math_evolve_opt.patch | 263,770 | 7c7e9bf09fe89fa41846f1dc8b2ad50d44b3975514bbc79f48e1e474fcead078 |

一次入力：

- ZIP: https://drive.google.com/file/d/1jnOmEi0Pdw484yqA7icbbN5YGUSO6hz0/view?usp=drivesdk
- Patch: https://drive.google.com/file/d/1nTO8ooLqD2MGRdyvKOhCdkCBDBa5nhVJ/view?usp=drivesdk

確認した事項：

- Driveメタデータのサイズ・MD5と取得したバイト列が一致。
- ZIP CRC検証成功。展開後36ファイル、合計4,509,344バイト。
- 36ファイルは、変更対象34ファイル、統一差分、デプロイスクリプトという構成。
- ZIP内のパッチと単体配布パッチはバイト完全一致。
- `git apply --stat` は34ファイル、4,266追加行、186削除行。
- 提供ファイル群に対する `git apply --check --reverse` は終了コード0。
- 隔離したコピーだけに逆適用して前像を再構成。パッチのold/new blob短縮ハッシュと実際のGit blobハッシュを照合し、前像34/34、後像34/34が一致。
- 再構成した前像への正方向 `git apply --check` も終了コード0。

これは配布パッチと同梱ソースの内部整合性を示す。ユーザーのWindows側チェックアウトへの適用成功、現在のGitHub mainへの適用成功、完全な依存ツリー、CUDAビルド、インストール済みバイナリの一致を証明するものではない。固定base commitを示す配布manifestは見つからなかった。詳細なblob照合は `patch_blob_check.json` を参照。

## 2. 報告された7修正の反映

行番号は今回取得したパッケージを基準とする。

| # | 修正 | 確認結果 | 主な箇所 |
| --- | --- | --- | --- |
| 1 | baselineへの未定義DoSA変数混入除去 | 反映確認。4-head ReLU和と末尾加算を維持 | qsa_select.cu:39 |
| 2 | 複数query行でのfloat4非整列store | 行頭の16-byte判定とscalar fallbackを確認 | qsa_select.cu:4545 |
| 3 | HIP guardとstub | CUDA-only guardとfalse/0のHIP stubを確認 | qsa_select.cu:4057, 4854 |
| 4 | 相対margin・suffix和・外向き演算 | 反映確認。ただし後述F1の誤上界が残る | qsa_select.cu:4299, 4331, 4595 |
| 5 | L2 sentinelとrouter近似の干渉 | ub1/lb1が非負の場合だけ近似するguardを確認 | qsa_select.cu:4627 |
| 6 | Chebyshev半幅の外向き丸め | L1/L2でmax(sub_ru(hi,c),sub_ru(c,lo))を確認 | qsa_select.cu:4112, 4157 |
| 7 | ゼロ重みのみValue-Skip | ea/eb != 0によりNaN weightもactiveになる | qsa_decode_attn.cu:317, 733 |

空集合は `joint_ub=0.0f`（qsa_select.cu:4308）で修正済み。CPUカプセルは全点の軸射影min/maxを取り直すよう修正され、CPU時間上界にも部分集合差分と連続skip時の履歴更新が入っている。

Value-SkipのNaN保存はweight側についての確認である。VにNaN/Infを許す場合、基準の `0 * NaN` とゼロ重みでのV読出し省略は同じ結果にならない。保証対象を有限Vに限定するか、別途異常値処理を定義する必要がある。

## 3. F1 — 高重要度：FP32合成クエリでExact上界が破れる

### 対象と原因

`engine/src/kernels/cuda/qsa_select.cu` の `photon_joint_box_ball_bounds`。

- 4315行で部分集合クエリをFP32で逐次加算。
- 4331行で誤差marginを最終dotの大きさに基づいて計算。
- 4337行で独立上界と部分集合上界の最小を採用。

実数上の部分集合恒等式は正しいが、合成クエリの丸め残差が現在の包絡に含まれていない。大きな正負の寄与が打ち消し合うと、最終dotだけに基づくmarginでは誤差を覆えない。

### 有限値だけの反例

u = 2^-23、残り126次元を0とする。

```text
k  = (2^20, -2^20, 0, ...)
q0 = (1+2u, 1+u, 0, ...)
q1 = (1+3u, 1+2u, 0, ...)
q2 = q3 = 0
```

グループ内のキーを同一にすればBox幅も球半径も0。基準scorerの2つのhead dotは各0.125、合計スコアは0.25。

FP32の合成クエリは `(2+4u, 2+4u, 0, ...)` に丸められるため、合成dotが0になる。別の部分集合に単独headがあるので、部分集合最大値は0.125と小さなmarginまでしか上がらない。

CPU binary32モデルとホストC++で確認した結果：

| 値 | 結果 |
| --- | ---: |
| 基準スコア | 0.25 |
| 独立上界 | 0.25004252791404724 |
| 最終上界 | 0.12501125037670135 |
| 最終下界 | 0.2499774992465973 |

**上界 < 真のスコア**であり、さらに**上界 < 下界**という区間の内部矛盾が発生する。

競合キー `(0.1f,0,...)` のスコアは0.20000006258487701、下界は0.19998803734779358。L2閾値をこの下界から作ると、補正後cutoffは約0.199978で、0.25の勝者グループが誤棄却される。

具体的な階層構成：n_bid=1024、max_blocks=1026、L2は4ノード。第2ノード（256ブロック）に反例キーを置き、他3ノードを競合キーとする。cap=2051ならcap_blocks=513、L2の必要ノード数は3になり、4ノードから閾値が作られる。反例ノード配下のL1はsink/local保護外で、qsa_select.cu:4441のL2 gateからcompactまで除外が伝わる。この構成のGPU実行は行っていないが、分岐条件をコードとCPU数値で確認した。

積が2の冪による正確なスケーリングになる反例なので、FMAの有無だけで解消する問題ではない。

### 修正方針

合成クエリの各成分に上下区間を持ち、丸め残差とグループの座標上限から追加誤差を包絡する。dotの丸めには最終dotだけでなく絶対積和に基づく誤差評価が必要。安全な包絡を作れない場合はグループを棄却せず、基準scorerで評価する。

`lb > ub` は検出して全評価へ戻すべきだが、この検出だけですべての誤上界を防げるわけではない。固定marginの増大だけでも全入力保証にはならない。

当該PHOTON経路を検証目的で無効化する値は `STRATA_PHOTON_KV=0`。ただし、これはパッケージ内の別のカーネル変更を無効化したり、パッケージ全体の正確性を保証したりする設定ではない。

`engine/src/core/nv_defaults.cpp:396` は、条件を満たすmixed Ampere以降の構成で `STRATA_PHOTON_KV=1` を既定候補へ追加する。`apply_nv_mixed_defaults` は明示済み環境変数を上書きしない。したがって問題箇所を、常に未使用の研究コードと扱うことはできない。

## 4. F2 — 高重要度：デプロイが失敗後も古いexeを配布・公開し得る

対象：`deploy_strata_v01110.ps1`。

- 1行：PowerShell 5.1対応を宣言。
- 17行以降：checkout、pull、apply check、applyの終了コードを検査しない。
- 46行：cmake buildの終了コードも検査しない。
- 48行：ビルド成功の代わりに、strata.exeの存在だけを確認。
- 57行：既存のbackupを同一名で上書きし得る。
- 66行：manifestのhash/sizeは表示するだけで更新しない。
- 71行：`git add -A` で無関係な既存変更もstageし得る。
- 74行以降：SkipPush未指定ならmain push、tag push、GitHub Release作成。

PowerShellの外部プログラムの非ゼロ終了は、通常 `$LASTEXITCODE` に記録される。`$ErrorActionPreference='Stop'` だけでnative failureの全経路が停止すると仮定できない。

一次資料：

- https://learn.microsoft.com/en-us/powershell/module/microsoft.powershell.core/about/about_error_handling?view=powershell-7.6
- https://learn.microsoft.com/en-us/PowerShell/module/microsoft.PowerShell.core/about/about_automatic_variables?view=powershell-5.1

古いBuildDirにstrata.exeが残っていれば、今回のパッチ適用またはビルドが失敗しても、古いexeの存在確認を通過して上書き配布し得る。さらにBuildDirはRepoDirと独立した固定値で、CMakeCacheが今回のsource checkoutを指すかも検証しない。

`-SkipPush` はpush/tag/releaseだけを止める。ローカル上書きとcommitは止めない。実行後のDONEメッセージはSkipPush時にもreleasedと表示する。

### 修正方針

全外部コマンドを非ゼロ終了時にthrowするwrapperで呼ぶ。固定baseの隔離worktreeを使い、build source、geometry、CUDA architecturesを照合する。ビルド成功後の成果物とSHAを確定し、インストール対象数と各hashを検証する。バックアップは再実行で元を失わない識別子を付け、実際のmanifest形式に従って更新する。stage対象を今回の変更に限定し、install/publishは明示的な独立操作にする。

今回、このデプロイスクリプトは実行していない。

## 5. F3 — 条件付き：auto経路のshared scratchは複数streamで競合する

`qsa_select.cu:4819` の `static DevBuf bufs[16]` はGPUごとに1つ。mutexの保護は確保とポインタ取得までで、その後の非同期GPU実行は保護されない。同じGPUの異なるstreamで同時に呼ぶと、階層情報やworklistを相互に上書きできる。ポインタ取得後、launch前に別呼出しがbufferを拡張して旧bufferを解放する競合も構成できる。

単一streamに限定した運用ではこの並行実行条件は成立しない。実機でraceを観測したという意味ではない。また、q4_attn.cuのper-layer state/work経路とは別の所見である。

修正にはstream/session単位のbuffer、GPU完了イベントを用いた貸出管理、またはGPU実行完了まで含む直列化が必要。host mutexをlaunchまで延長するだけでは、別streamのGPU実行の重なりを防げない。

## 6. CPU参照部品の確定不一致

### F4 — 時間インデックスが追加キーを無視

`hyper_photon_spacetime.hpp:58` のbuildは個数を固定する。`select_topk_exact` は新しいn_blocksを受け取るが、構築済みcapsuleだけを走査し、新しい個数を更新検証に使用していない。

```cpp
float keys[] = {1, 2, 100};
float q[] = {1};
strata::kernels::HyperPhotonSpacetimeIndex index(1, 1);
index.build(keys, 2);
auto ids = index.select_topk_exact(keys, 3, q, 1, 1);
```

提供ヘッダーをg++で実行した結果：`returned=1 expected=2`。

構築時の個数と世代を検証し、不一致なら拒否・全探索・再構築のいずれかを行う必要がある。自己回帰で追記する場合は、新規キーの取り込みと変更グループの時間キャッシュ無効化を実装する。

### F5 — スペクトル基底が非直交化しTop-Kを誤る

`photon_spectral_qmc.hpp:171` の1-pass Gram-Schmidtでは、ほぼrank 1の入力にrank 4を要求したときに丸め残差を新しい軸として正規化し、直交性を失う例がある。87行・112行の「全ノルム二乗から投影ノルム二乗を引く」式は、この状態では正しい残差ノルムにならない。

g++ C++17、`-O2 -ffp-contract=off`、D=4、32キー、rank=4、power iteration=2、seed=19、Top-4で、提供ヘッダーを実行して確認した結果：

```text
got       = 1,22,6,0
reference = 1,22,6,23
```

入力生成のnormal_distributionは標準ライブラリにより変わり得るため、結果JSONには今回使った全入力のbinary32ビット列も保存した。再現用スクリプトは同じ生成方法とコンパイル条件を含む。

直交性・数値rankの検査、rank切下げ、再直交化と、保証が成立しない場合の全探索フォールバックが必要。

## 7. CPU部品とCUDA本番経路の配線

提供ZIP全体を、パッチ重複と文書を除外して以下で検索した。

```text
HyperPhotonSpacetimeIndex
CStarNCKartHierarchy
SpectralSubspaceIndex
hyper_photon_spacetime.hpp
photon_cstar_nckart.hpp
photon_spectral_qmc.hpp
```

一致はそれぞれの定義・コンストラクター・ファイル名コメントのみ。提供範囲で、呼出しまたはincludeは見つからなかった。

qsa_select.cu:4783の実際のCUDA launch列は、L2 Box∩Ball＋subset、閾値、L1 Box∩Ball＋subset、compact、clear、生存キー精査という構成。CPUヘッダーのカプセル・時間キャッシュ・C*楕円体をCUDA経路へ配線した証拠はない。

これはユーザーPC全体や、パッケージ対象外の全ソースの不存在証明ではない。提示されたCUDA実装を根拠に、時間方向のL1ゼロリード率やC*楕円体の効果まで実機実績として説明することは、現時点では裏付けられない。

## 8. 推論時探索に関する補足

追加の読み取り専用レビューで、`terminal/serve/server_parts/photon.py` に次の整合問題も確認した。上記CUDA反例とは別の機能の所見である。

- weighted_majorityの最終選択は重み付き票なのに、早期停止は回答件数で判定する。n=4、early_stop_ratio=.75、min_quorum=3で、Aのlogprob=-10が3件先に完了し、Bのlogprob=-.01が後から来る例では、早期停止はA、全件評価はBになる。重み付きmodeでは未完了票の上界を考慮するか、早期停止を無効にする必要がある。
- AB-MCTSのdeepenでは親回答を `_ab_mcts_parent_content` へ保存するが、server.pyにその値の消費箇所がなく、同じtoken IDsを再送する。現状の親回答・feedbackを入力へ組み込む処理が不足している。温度を変更した再サンプリングと、親回答の修正を区別して表示する必要がある。

## 9. 受入れへ進むための具体的な順番

1. F1の包絡を修正し、添付反例で基準スコアが上下界に含まれることを確認する。証明が成立しない経路は基準全評価へ戻す。
2. F2の適用・ビルド・インストール・公開の失敗停止を修正する。古いexeを置いた状態でビルド失敗を注入し、コピーも公開も実行されないことを検証する。
3. 固定base commit、全対象ファイルhash、コンパイルオプションとモデル形状をmanifestに記録する。
4. CUDA 13.5でsm_86/sm_120の実ビルドを実施し、nq>=2、末尾セル、同点、Graph再生、異なるstreamの並行呼出しを対象に検証する。
5. 同一基準scorerと同じセル・ID順序を比較したうえで、実モデルのクエリ列と実入力長を用いた速度測定へ進む。

CUDA成功を報告する際は、CPUの式検証、CPUヘッダー実行、CUDAビルド、GPU選択一致、全体生成一致を別々の結果として記載する。

## 再現用ファイル

- `reproduce_findings.py` — 元パッケージを変更せず、CPU数値式と2つのヘッダー反例を実行。
- `reproduction_results.json` — 今回の実行結果と入力bit列。
- `patch_blob_check.json` — 34対象の前像・後像blob一致記録。
- `source_manifest.json` — 元配布物および同梱ファイルのSHA-256。

実行例：

```sh
python3 reproduce_findings.py /path/to/extracted/package --output reproduced.json
```

スクリプトの終了コード0は監査処理が完了した意味であり、対象実装の合格を示すものではない。
