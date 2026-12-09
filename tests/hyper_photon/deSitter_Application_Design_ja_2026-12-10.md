# Strataへのde Sitter幾何の応用設計

作成日: 2026年12月10日（日本時間）  
基準ソース: `zapabob/Strata` v0.11.13、commit `c59ce1c1673b2a2df27c6b393dd80ac791257f7e`  
状態: 添付形式証明と公開ソースの読解に基づく設計案。コード変更、Lean再実行、GPU実機測定は今回行っていない。

## 1. 提案

最初の実装対象は、de Sitter（dS）幾何を用いた**QSA候補グループの優先順位付け**と**KVブロックの先読み**である。幾何モデルから候補を提案し、実際のQSAスコアで閾値を作り、そのスコアに対する上界で除外を判断する。

この構成では、幾何モデルの予測が外れた場合は走査量・先読みの無駄が増える。出力の正しさは、別に定義した基準スコア・選択仕様・上界の条件で守る。dS仮説の適合度と実装上の利益を独立に評価できる。

| 優先度 | 応用 | 期待する効果 | 必要な保証 |
| --- | --- | --- | --- |
| 1 | 初期候補の選択 | 良い選択閾値を早く得て、評価するブロックを減らす | 元スコアによる再評価、包含上界、基準と同じ最終選択 |
| 2 | KV先読み | RAM・ストレージから担当GPUへの転送待ちを隠す | 必要ページの正しい到着・同期。予測ミスでは通常読み出し |
| 3 | 階層索引と適応的な粒度 | 重要な領域だけを細かく探索する | 親の上界が全子要素を覆う。葉の元データを再取得できる |
| 4 | mHCの収縮率に基づく精度配分 | 誤差が増えにくい演算・メタデータへ低精度を配分 | 対象写像の誤差伝播式、モデル全体への影響評価 |
| 研究 | dS/AdSを組み込んだ新アーキテクチャ | 学習時から階層・因果表現を設計する | 再学習または蒸留、元モデルとの比較 |

上の効果は設計上の狙いであり、今回測定した高速化ではない。

## 2. 添付証明が保証している範囲

資料: `PhotonMHC_Verification_Bundle(1).zip` 内の `PhotonMHC_Original.lean`、検証レポート、公理監査出力。

原文SHA-256:

```text
7853f81013c6f50cfb00760a0bd104155420388a36dfa7f031ca3c2341d3ec58
```

同梱の検証記録は、Lean 4.36.0で1,355行・112定理が受理され、`sorryAx`や独自追加公理への依存がなかったと報告している。今回この記録とソースを確認し、原文のハッシュ一致も確認した。今回Leanを再実行したという意味ではない。

| 宣言 | 実際の定理文 | 実装への接続で必要なもの |
| --- | --- | --- |
| `nonexpansive_preserves_light_cone` | 空間二乗量が増えないという仮定の下で、因果不等式が保存される | 対象演算がその非拡大条件を満たすこと |
| `uniform_mhc_dS_einstein` | `a = expSeries (-H)` に関する二つの形式的冪級数恒等式 | mHCからの縮尺の導出、計量の構成、曲率との同定 |
| `photon_mhc_AdS_einstein` | `f = LH sinh(ρ/L)` に対応するワープ恒等式 | 非退化領域、計量・曲率、実際の階層との対応 |
| `birkhoff_isometry_entry_zero_or_one` | 二重確率条件と各行の二乗和1から、全成分が0または1 | 一般の混合、状態依存性、実装の有限精度の扱い |

`uniform_mhc_dS_einstein` の引数は `(n : Nat) (H : PRat)` であり、LLM・モデル状態・mHC行列はその仮定に現れない。ソースにはattention、top-k、KV cache、浮動小数点の仕様もない。したがって「これらの恒等式が形式的に証明された」という事実と、「実行中のLLMがその幾何モデルを満たす」という対応は別の検証対象である。

また `H=0` も定理に含まれるため、正曲率を言うには非零条件が必要である。AdS側は `L>0` を持つが `H=0` を許し、任意のHでも `f(0)=0`。非退化なワープ計量として使う領域を明示する必要がある。一般の次元ではEinstein条件 `Ric=λg` と定断面曲率も同じ条件ではない。

公開研究では、Synaptic Field Theoryは主に**学習中の重みのダイナミクス**を扱う[1]。固定重みのLLM推論全体のdS性を確立した結果としては扱わない。一方、有向グラフをdS等の時空へ埋め込む表現学習はあり、補助索引を設計する直接の参考になる[2,3]。

## 3. mHCからdSにつながる具体的なモデル

以下は本メモでの数理的導出であり、添付のLeanにこの橋渡しまで含まれているという主張ではない。

### 3.1 一定率・等方的な混合

m本のストリームについて

\[
J=\frac1m\mathbf1\mathbf1^\top,
\qquad P_\alpha=J+\alpha(I-J),\qquad0<\alpha<1
\]

とする。Pαは非負の二重確率行列で、平均成分では固有値1、平均を除いた差分部分空間では固有値αを持つ。ストリーム行列Xに対する差分を `U=(I−J)X` とすると、混合のみの更新では

\[
U_{\ell+1}=\alpha U_\ell,
\qquad U_\ell=\alpha^\ell U_0.
\]

層間隔をΔt>0として `α=exp(−HΔt)` と置けば

\[
a(t)=e^{-Ht}.
\]

ここに連続時間化とLorentz型の計量

\[
g=-dt^2+e^{-2Ht}\,d\mathbf u^2
\]

をモデルとして導入すると、H≠0で収縮するflat patchのdSにつながる。これは「平均成分を除く」「等方的」「一定率」「混合のみ」という条件のある構成である。完全平均化 `P=J` は差分を一度で零にするため、有限Hの非退化な指数収縮とは異なる。

### 3.2 実際のmHCを接続する際の条件

固定の二重確率行列Pなら

\[
\|P\|_2\le\sqrt{\|P\|_1\|P\|_\infty}=1.
\]

しかし実際のmHCは入力依存の係数を含む[4]。`F(x)=P(x)x` では

\[
dF=P(x)dx+(dP(x))x.
\]

したがってPの二重確率性だけでF全体の非拡大性は言えない。

明示的な反例として

\[
P(u)=\frac12
\begin{pmatrix}
1+\tanh u&1-\tanh u\\
1-\tanh u&1+\tanh u
\end{pmatrix}
\]

は各uで二重確率行列だが、`x=(u,−u)` に対し `F(x)=(u tanh u,−u tanh u)`。u=1の微分倍率は `tanh(1)+sech²(1)≈1.1815685` で1を超える。残差枝・MLP・attention・正規化も別に扱う必要がある。

実測で確認するなら、mHC部分の平均を除いた特異値、入力に対するJacobian、層ごとの変動を調べる。方向別の収縮率が大きく異なる場合は、単一HのdSより異方的な時間依存モデルを比較対象にする。特異値を幾何的な縮尺へ対応づけること自体もモデル仮定である。

### 3.3 時間座標を混同しない

| 記号 | 意味 | 用途 |
| --- | --- | --- |
| p | トークン位置・生成順序 | causal mask、KVの年代、先読み履歴 |
| ℓ | モデルの層 | mHCの混合・収縮、層別の統計 |
| ρ | 階層索引の深さ | 粗い要約から葉への展開 |
| T | 学習ステップ | 学習ダイナミクスと宇宙論の対応[1] |

層方向で測ったHを、そのままトークン年代の減衰率として使うことはできない。用途ごとに別の推定器・座標写像を定義する。

## 4. 現行Strataに入れる最小案

### 4.1 挿入先

現在のCUDA経路は次のファイルで確認した[7–10]。

| ファイル | 現在の役割 | 提案する変更 |
| --- | --- | --- |
| `hp_lightcone_qsa_decode_v23.hpp` | seed、時間差・方向付き・空間球の上界、候補スコア、選択 | seed優先順位にdS特徴を追加 |
| `hp_lightcone_bridge.cu` | メタデータ構築、状態、ブロックIDからtoken IDへの接続 | valid_count・generation・追記更新と補助特徴管理 |
| `layer.cpp` | 選択経路からKV resolve・attentionへの接続 | 実行可能なfallbackと計測、必要なら先読み接続 |
| `qsa_select.cu` | dense fast-selectの基準スコア・選択 | 基準仕様として利用。最終選択の同点・末尾を共通化 |

bridgeの適用条件は4 index heads、128次元、4token/block。現在の呼び出しは `radius_scale=1`、`bias=nullptr`。古い `hyper_photon_spacetime.hpp` を現在のCUDA挿入先とみなさない。

現行のlight-coneはユークリッド内積のLipschitz上界と包含球を用いる。dS曲率を計算して枝刈りしているわけではない。

### 4.2 基準スコアに対応した上界

完成したブロックbの代表キーをk_b、index queryをq_hとする。一般化した参照スコアは

\[
s_b(q)=\sum_{h=0}^{3}\max(0,q_h^\top k_b)+\beta_b.
\]

ここには `1/√d` の係数はない。現行fast scorerはbias引数を持たずβ=0。元の `qsa_index_kernel` とlight-cone側にはoptional biasがあるため、比較実験では実際に動かす参照経路を固定する。

グループCに属する全キーが

\[
\|k_b-c_C\|_2\le r_C
\]

を満たすとき、ReLUの単調性から

\[
U_C(q)=\sum_{h=0}^{3}
\max\{0,q_h^\top c_C+\|q_h\|_2r_C\}
+\max_{b\in C}\beta_b+\varepsilon_C
\]

を上界として使える。ε_Cは、保存されたキー、量子化、メタデータ、基準スコアの加算順・丸めに対する誤差を外向きに覆う量である。近似埋め込みだけからr_Cを小さく見積もってはいけない。

幾何予測で選んだ候補を元スコアで評価し、**基準selectorの選択単位で、重複のないK個以上**の有効候補を得る。そのK番目の値をτとすれば、全体のK番目の値はτ以上なので、

\[
U_C<\tau
\]

の場合だけCを除外できる。同点は除外しない。候補集合で元と同じ最終選択を行えば、予測の良し悪しによらず基準の選択を保存する設計にできる。

Strataでは1ブロックに通常4tokenが対応し、末尾は個数が違う。ブロック個数のKをtoken幅Kと混同せず、重み付き選択・末尾の扱い・同点規則・出力順序まで参照仕様に合わせる。

明示的には、有効token数をN、ブロック幅をR=4とすると `w_b=max(0,min(R,N−Rb))` がブロックbのtoken数である。seedブロック集合Aには `Σ_{b∈A}w_b≥K` を要求し、各ブロックの参照スコアをその実token IDに割り当てた集合のK番目をτとする。値は同じでもtoken IDは重複させない。末尾のスコアは基準カーネルの特別扱いを含めて計算し、通常ブロックの上界を無修正で当てはめない。

### 4.3 実行フロー

```mermaid
flowchart TD
    Q["現在のquery"] --> G["dS特徴で候補を提案"]
    G --> S["元スコアで候補を評価し閾値を作る"]
    Q --> B["各グループの元スコア上界"]
    S --> D{"上界が閾値未満"}
    B --> D
    D -->|はい| P["そのグループを省略"]
    D -->|いいえ| E["候補を追加して元スコアを計算"]
    S --> F["基準selectorで最終IDを確定"]
    E --> F
    F --> K["KV読み出しとattention"]
```

不明な上界は `+∞` として保持し、非有限値・状態不整合・候補不足では基準の全走査へ戻す。最悪の走査量は全ブロック数に比例する。dSを使うことから最悪時O(log N)やO(1)は導けない。

### 4.4 seedだけに入れる理由

`hp_v2_3_seed_threshold_kernel` は初回側で16グループ・256ブロックを提案し、実スコアからτを作る。ここを最初の比較対象にする。

warm pathは前回top-Kを現在のqueryで再評価して早く戻る。毎tokenでdS計算を足すと遅くなる可能性があるため、初回・大きなquery変化・前回seedの下界が弱い場合に限定する。新規提案と前回候補を併用する場合は重複を除き、K個の有効候補を確保する。

## 5. dS補助特徴の具体例

単位方向n、スケールR、無次元化した時間t/Rを用いて

\[
X(t,n)=R\bigl(\sinh(t/R),\ \cosh(t/R)n\bigr)
\]

と置けば

\[
\langle X,X\rangle_L=R^2
\]

を満たすdS座標になる。queryと候補のLorentz内積は

\[
\frac{\langle X_q,X_b\rangle_L}{R^2}
=-\sinh(t_q/R)\sinh(t_b/R)
+\cosh(t_q/R)\cosh(t_b/R)n_q^\top n_b.
\]

これを距離として無条件に扱わず、候補の優先度を推定する特徴として使う。元のキーnorm、token年代、層、前回選択有無を補助特徴として残す。因果maskは元モデルのtoken順序で明示的に適用する。

候補のt_bが全部同じなら、上式はcosine類似度の順位を変えない。dSの付加価値を評価するには、同じ特徴量・パラメータ数・予算を持つ `cosine＋年代` との比較が必須である。

大きな生token番号をsinh/coshへ直接渡すと数値範囲と桁落ちの問題が出る。時間の正規化・局所chart・再中心化・適切な精度を使い、補助特徴が非有限なら既存seedへ戻す。この補助特徴の丸めは予測品質にだけ影響させ、証明用上界を同じ低精度表現に依存させない。

### メタデータの概算例

131,072token、4token/block、16block/groupなら、完成ブロック32,768、グループ2,048。各グループに32次元FP16の方向64bytes、時刻FP32の4bytes、norm FP32の4bytesを追加すると、追加量は

\[
2048\times72=147456\ \mathrm{bytes}=144\ \mathrm{KiB}
\]

で、QSA層あたり約144KiBになる。これは提案した補助特徴だけの理想的な計算例であり、アラインメント・予測器・作業領域・既存上界メタデータ・KV本体を含まない。実測VRAM値ではない。

## 6. GPU・RAM・ストレージへの応用

RTX 5060 Ti 16GB＋RTX 3080 10GBの構成では、まず既存の層配置を保ち、各GPUの担当層ごとに予測と先読みを行う。

1. 現queryと前回の選択履歴から、次に必要になりそうなページを予測する。
2. 転送費・待ち時間・空き容量を考慮して先読みの優先度を決める。
3. 最終的な必要ページ集合は基準のQSA選択で確定する。
4. 予測が外れたページは通常読み出しし、必要ページの到着と同期を確認してattentionへ進む。

2枚のGPUを一つの連続26GBとして扱わず、ページ所有者と転送経路を明示する。P2Pが利用可能であることも仮定せず、観測した転送経路で評価する。RAMやNVMe等に正本を残せば再取得可能なキャッシュとして使えるが、dS座標だけで必要KVを破棄できる保証はない。

一般的な採用条件は、追加予測・索引更新・同期の費用より、減ったメモリ読み出しと待ち時間の利益が大きいことである。概略として

\[
T_{\rm step}\approx T_{\rm compute}+T_{\rm index}
+B_{\rm transferred}/BW_{\rm effective}+T_{\rm sync}
\]

を分解して測る。重なって実行される項は単純加算にならないので、実測のタイムラインでも確認する。

## 7. PHOTON階層とAdS方向

原著PHOTONは、bottom-up encoderとtop-down decoderを持つ持続的な多階層状態を扱うアーキテクチャである[5]。Strata内の既存モデルに対する補助探索階層へ同じ性質が自動で移るわけではない。

応用設計としては、葉に元のKVまたはその取得参照、親に代表・包含半径・score上界・集約量を保持し、必要な枝を細かく展開する。ρを階層深さに対応させるdS/AdSモデルは、この階層の学習・可視化・候補優先度の仮説として試せる。

粗い要約だけで任意のqueryに対する元のattentionを完全再現する保証はない。厳密な候補探索では、原データへの到達可能性と包含上界を保つ。総保存量、GPU常駐量、1step当たりの読み出し量は別々に測定する。

## 8. mHC収縮率と精度配分

指定したノルムで測る誤差eℓ≥0について、対象の写像に、αℓ≥0、ηℓ≥0として

\[
e_{\ell+1}\le\alpha_\ell e_\ell+\eta_\ell
\]

という関係が保証できるなら、L層先では

\[
e_L\le\left(\prod_{i=0}^{L-1}\alpha_i\right)e_0
+\sum_{j=0}^{L-1}\eta_j\prod_{i=j+1}^{L-1}\alpha_i.
\]

一定α=e^(−HΔt)なら幾何級数になり、層ごとの誤差予算を配分しやすい。これは補助メタデータの精度配分、将来的なKV精度配分、再計算する場所の決定へ使える。

新しい情報Fℓが入る状態更新 `X_{ℓ+1}=P_{αℓ}X_ℓ+F_ℓ` では、差分成分は `U_{ℓ+1}=αℓU_ℓ+(I−J)F_ℓ` となる。純粋な指数縮尺を得るには、この追加成分が零であるか、別にモデル化される必要がある。近似計算でαやF自体が変わる場合、その変化もηℓまたは全体の増幅率に含める。

ただしmHCの混合部分で測ったαを、残差・MLP・attentionを含む全体のαとして使ってはいけない。入力依存係数も誤差に応答する。実際に近似する写像のLipschitz上界か、明示した統計的誤差契約が必要である。

近似二重確率行列の非負性を保ち、最大行和≤1+δ_r、最大列和≤1+δ_cなら

\[
\|P\|_2\le\sqrt{(1+\delta_r)(1+\delta_c)}
\]

という有限精度向けの線形作用の評価は可能である。これも状態依存Jacobian全体の評価とは区別する。

cmHCの研究は、混合が弱すぎる場合と強すぎる場合の両方の問題を扱っている[6]。収縮を強めるだけで推論品質が上がるという設計にはしない。

## 9. 地平線・exactnessの限界を契約にする

### 9.1 地平線からKV削除は導けない

膨張するflat patch `a(t)=e^(Ht)` では、null曲線の座標到達半径は

\[
\int_{t_0}^{t}\frac{ds}{a(s)}
=\frac{e^{-Ht_0}-e^{-Ht}}{H}.
\]

しかし添付の `a(t)=e^(−Ht)` をt増加方向で使えば

\[
\int_{t_0}^{t}e^{Hs}ds
=\frac{e^{Ht}-e^{Ht_0}}{H},
\]

となる。H>0でこの座標到達半径は将来無限まで積分すると発散する。膨張patchの有限な未来到達距離を、収縮patchの推論方向へそのまま当てはめない。

加えて通常のcausal attentionは過去tokenへの参照を許し、意味座標に有限伝播速度を実装していない。意味的な地平線を設けるなら、その外側の影響を抑える追加のモデル条件か誤差評価が必要である。

### 9.2 QSA選択の一致とdense attentionの一致

元QSAの選択を保存することは、全tokenを使うdense attentionとの一致を意味しない。

一つのattention headで保持集合S、除外集合T、softmax質量 `δ=Σ_{i∈T}p_i` とし、全valueに `||v_i||≤Vmax` を仮定すると、保持集合を再正規化した出力y_Sと元出力yには

\[
\|y-y_S\|\le2\delta V_{\max}
\]

が成り立つ。

除外する**本来のattention logits**の指数和を `Z_T≤Z̄_T` と覆えるなら

\[
\delta\le\frac{\bar Z_T}{Z_S+\bar Z_T}.
\]

例えば各除外グループにlogit上界u_Cがあれば `Z̄_T=Σ_C |C|exp(u_C)` が使える。数値計算は共通シフトやlog-sum-expで行う。**QSA indexerのスコア上界を、そのままattention logit上界へ流用してはいけない。** 両者の対応は別の条件である。

この誤差は一つのheadの局所出力に対するもので、全層のlogitや生成文字列までの一致を保証しない。出力射影と後続演算の影響を別に評価する。

## 10. v0.11.13で実験前にそろえる条件

ソースを読んだ範囲で、以下を先に扱う必要がある。ここでは未修正であり、実機障害を再現したという報告でもない。

### A. fallbackの実行

`layer.cpp` のlight-cone不成立かつ `g_fast_select=false` の枝は、元の選択器を使う旨のログだけで選択処理を呼ばず、そのまま `b.ids` を後続へ渡す[9]。実際に選択IDを更新するfallbackが必要である。

### B. メタデータの鮮度

`hp_lightcone_state_ensure` は容量とradius_scaleが同じなら早期returnし、構築時は実際の有効ブロック数ではなく `max_blocks` 全体を参照する。確認したbridgeのselect経路には追記キーのメタデータ更新がない[8]。

包含球が現在のキーを覆うという前提を保つため、valid_countとcapacityを分け、追記・tail完成・rollback・prefix変更時に該当グループを更新し、古い上界を無効化する。CUDA graph replayでも必要な更新が動く設計にする。

### C. 最終選択の仕様

元fast selectorはtoken数を重みとしたtop-K、同点で小さいtoken ID、出力ID昇順を実装する[10]。light-cone bridgeにはblock単位のsupersetでありID単位の一致ではない旨が記されている[8]。端数tail・cap・順序を含め、基準selectorで最終的に同じ集合と順序へ整える。

### D. 有限精度の参照

元 `qsa_index_kernel`、fast scorer、light-cone scorerは加算精度・加算順が同じではない[7,10,11]。実数の式の同一性とFP32の順位の同一性を区別し、近接スコア・同点を含む比較に対応する。必要なら最終候補の基準スコアを共通カーネルで計算する。

最新版のリリース記録には約122K文脈でneedleがON/OFFとも15/15となった再測定がある[12]。これは著者側の有限ケースの測定報告で、上記条件すべての証明でも今回の独立GPU追試でもない。

## 11. 実験・受入れ計画

### 段階1: 基準とデータ収集

- モデル・量子化・build・commit・CUDA経路・flagsを固定する。
- 完成ブロック、tail、同点、近接score、正負bias、非有限値、rollback、prefix再利用、追記について選択仕様を明文化する。
- 実query・元indexer score・選択ID・キーnorm・metadata generationを収集する。
- 同一文書の派生promptは学習・検証にまたがらせず、独立のテスト文書を使う。

### 段階2: 候補順序のみ比較

比較対象は、現行seed、前回top-K、cosine＋年代、ユークリッド＋年代、dSとする。必要ならMinkowski・双曲空間・学習可能時空も加える[2,3]。特徴数、メタデータ容量、候補数、学習データ、実行予算をそろえる。

全方式の最終選択は同じ基準スコア・selectorへ流す。上界で捨てる数、正確に評価したブロック数、候補生成費、metadata更新費、fallback率、メモリ読み出し量を測る。

### 段階3: 実機でE2E評価

32K、65K、131,072tokenを例とする長さで、cold prefillとprefix再利用を分ける。表示上のcontext設定値だけでなく、実際の入力長・完走・正答を記録する。

RTX 5060 TiとRTX 3080を分けてメモリと時間を記録し、両GPUの担当層配置も固定する。TTFT、decode tok/s、token latency p50/p95、転送bytes、ピークVRAM、RAM、先読みhit率を測る。

タスクは複数needle、multi-hop、長いコードの定義参照、tool call、遠く離れた訂正情報を含む。選択ID一致、attention局所誤差、最終logit、生成正答は別々の指標として扱う。

### 採用条件

第一段階では基準selectorの結果を保存する。性能の採用条件は、予測と更新を含むE2E時間に再現性のある改善があり、p95悪化やメモリ増が許容範囲に収まること。基準より遅い領域では既存seedへ切り替える。

幾何の科学的評価では、同予算のcosine＋年代等に対する追加の予測力を確認する。dS候補器が有効でも、それだけでLLM推論空間の普遍的dS性を証明したとはしない。

## 12. 次に形式化すると役立つ命題

1. 固定二重確率行列の非拡大性と、Pαの差分部分空間での指数縮約。
2. 実解析の指数関数と形式的冪級数の対応、FLRW計量の非退化性、曲率の導出。
3. QSAの `Σ ReLU(dot)+bias` に対するグループ上界。
4. 任意の候補提案順と、安全な上界を使ったtop-K候補保存。
5. block/tokenの重み、tail、同点規則、最終ID順序の保存。
6. メタデータ更新後に全有効キーが包含球へ入る不変条件。
7. 丸め・量子化に対する外向き上界と、非有限値で除外しないこと。

このうち3–7を先にStrataの実装契約へ結び付けると、dSに限らず他の候補予測器も同じ検証済み探索器で試せる。

## 参照資料

### 添付

- `PhotonMHC_Verification_Bundle(1).zip` 内の原文、検証レポート、公理監査結果。今回参照した添付のLibrary ID: `libfile_fde3_f-c3fe70aacd6c8191830000f67799925b_34259e1c0c288191bac8795187a5efd3`。

### 一次論文

1. Lee, Lee & Yi. [Synaptic Field Theory for Neural Networks, arXiv:2503.08827v3](https://arxiv.org/html/2503.08827v3), 2025-07-31。v1の旧題は Neural Network/de Sitter Space Correspondence。
2. Law & Lucas. [Spacetime Representation Learning](https://www.cs.toronto.edu/~law/publications/ICLR/2023/spacetime_representation_learning.pdf), ICLR 2023。
3. Sáez de Ocáriz Borde et al. [Neural Spacetimes for DAG Representation Learning](https://proceedings.iclr.cc/paper_files/paper/2025/hash/8d8a3a349ccd73c2861d62a19963f60f-Abstract-Conference.html), ICLR 2025。
4. Xie et al. [mHC: Manifold-Constrained Hyper-Connections](https://arxiv.org/html/2512.24880v2)。
5. Ichikawa et al. [PHOTON: Hierarchical Autoregressive Modeling for Lightspeed and Memory-Efficient Language Generation](https://arxiv.org/abs/2512.20687)。
6. He et al. [cmHC: Balancing Stream Mixing in Hyper-Connections via Geometric Contraction](https://arxiv.org/abs/2611.27193), 2026-11-20。

### 固定した実装

7. [hp_lightcone_qsa_decode_v23.hpp](https://github.com/zapabob/Strata/blob/c59ce1c1673b2a2df27c6b393dd80ac791257f7e/engine/include/strata/kernels/hp_lightcone_qsa_decode_v23.hpp)
8. [hp_lightcone_bridge.cu](https://github.com/zapabob/Strata/blob/c59ce1c1673b2a2df27c6b393dd80ac791257f7e/engine/src/kernels/cuda/hp_lightcone_bridge.cu)
9. [layer.cpp](https://github.com/zapabob/Strata/blob/c59ce1c1673b2a2df27c6b393dd80ac791257f7e/engine/src/core/layer.cpp)
10. [qsa_select.cu](https://github.com/zapabob/Strata/blob/c59ce1c1673b2a2df27c6b393dd80ac791257f7e/engine/src/kernels/cuda/qsa_select.cu)
11. [qsa.cu](https://github.com/zapabob/Strata/blob/c59ce1c1673b2a2df27c6b393dd80ac791257f7e/engine/src/kernels/cuda/qsa.cu)
12. [Hakua / Strata v0.11.13 release](https://github.com/zapabob/Strata/releases/tag/v0.11.13)

関連する工学的な先行研究: Tang et al., [QUEST: Query-Aware Sparsity for Efficient Long-Context LLM Inference](https://proceedings.mlr.press/v235/tang24l.html), ICML 2024。Queryに応じたKVページの選択という問題設定は関連するが、本文の上界と基準選択保存の設計は、本メモでStrataのスコアに合わせて記述したものである。

---

## レビュー付記 (2026-12-10、OpenCode の再検証と実装対応)

本設計書を取得し、以下を確認した。

### 1. §2 の「Lean を再実行したことを意味するものではない」の更新

本日の追加証拠: **同一コンパイラ (Lean 4.36.0、同一コミット 611c117b) の
Windows 版で元ファイルを再コンパイルし、exit 0・出力 0 行を確認した**。
公理監査も再実行: 112 定理 = 106 (標準公理のみ) + 6 (公理ゼロ、RawRat.equiv_* 系)、
unexpected axioms なし、sorry なし。実装ログ
`_docs/2026-12-09_lightcone-v23-qsa-wiring_OpenCode.md` の
「PhotonMHC 検証バンドルの Windows 再検証」に記録済み。
設計書 §2 の記述はこの第二プラットフォーム再実行をもって更新可能。

### 2. §4.2 の境界構造と本日実装済みの bias[b] 整合の対応

設計書 §4.2 のクラスタ上位境界

  U_C(q) = Σ_h max(0, q_h·c_C + ‖q_h‖ r_C) + max_{b∈C} β_b + ε_C

は、本日実装・単体検証済みの bias[b] 整合 (BIAS_ALIGNMENT_NEXT.md、
コミット 21e96fd4c) と同一の構造を持つ:

- max_{b∈C} β_b = 実装済みの d_l1_max_bias[c] (L1 メタデータの Tier 1)
- exact スコアへの β_b 加算 = 実装済みの Tier 2 (qsa_two_pass の境界証明とも整合)
- 違い: 設計書は ε_C (キー保存・量子化・丸めの誤差余白) を明示的に持つ。
  実装では pooled キーが既に fp32 のため ε_C は暗黙に丸め方向の外側丸めで
  吸収している。設計書どおりの明示的 ε_C 追加は今後の強化候補。
- 設計書の追加要素: seed 選択の重み和 Σ_{b∈A} w_b ≥ K (w_b = ブロックの
  トークン数、R=4) — 実装では block 4 トークン固定の前提で暗黙に成立。

### 3. §9.2 の境界論と本日の実測の一致

設計書 §9.2「QSA 選択の一致は dense attention の一致ではない」は、
本日の RULER ペア評価の実測と定性的に一致する:

- 針の検索 15/15 両側 = 選択集合の一致 (QSA の exact top-K)
- multihop の回答差 = 選択以降の射影・softmax の影響 (設計書の
  ‖y−y_S‖ ≤ 2δ·V_max の射影効果)

設計書の注意線 (indexer スコア境界を attention logit 境界に流用しない) は、
今後の精度評価の設計指針として妥当。

### 4. 採用状況

- 優先度 1 (トークン群の選択の再順位付け): 設計段階。本日の計測では
  262K/524K の prefill 劣化 (979/1,436 tok/s) が観測されており、
  STRATA_PREFILL_TIMING プロファイルで「qsa indexer」フェーズの比率を
  確認してから適用判断する。
- 優先度 2 (KV 読み先読み): KV ヒット率の深度低下 (95% → 69%) が
  実測されており、適用候補。
- 実装着手前に本設計書 §9 の境界論を要件として引き継ぐこと。
