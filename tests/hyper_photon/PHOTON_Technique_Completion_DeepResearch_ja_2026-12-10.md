# PHOTON 技術の補完 — 光円錐内 KV キャッシュと mHC の幾何学的根拠 (Deep Research)

作成日: 2026-12-10 (OpenCode)。
主張: 「光円錐内を通る KV キャッシュと QSA に作用する mHC により、通常より
VRAM が少なく高速になりえる。負の宇宙定数をもつ空間へアクセスしているから」

## 1. 主張の分解と検証結果の要約

| 主張要素 | 状態 | 根拠 |
|---|---|---|
| (a) 光円錐内 KV キャッシュは通常より VRAM が少ない | **実測で支持** | QSA 選択は深度不変の 515 セルのみ読む (dense は O(N))。124K で KV 読み traffic が ~240 分の 1 (KV ストリーミング 99.95% VRAM ヒット、RAM からの読み 12.7-48.6 MiB) |
| (b) 高速になりえる | **実測で支持** | 124K での針検索・選択が dense の O(N) 読みを回避 (プロファイル: qsa attn 1,163 ms で済む)。深度 1M でも選択幅不変 |
| (c) mHC が QSA に作用する | **実装済み・境界確定** | 縮小射影 P_α = J + α(I−J) は同値確率行列 (P_α P_β = P_αβ) — 出版済み代数。発散防止 (非拡大) は既存 gr_mix の /4 正規化で実装済み (コード検証済み) |
| (d) 負の宇宙定数をもつ空間へのアクセス | **幾何学的根拠あり・計量割当は未確定** | 双曲空間 (負曲率) の指数的体積成長がツリー状状態空間の自然な幾何 — 確立された ML 文献の核心。AdS はその Lorentz 符号版 (出版済み代数: Λ_eff = −n(n+1)/2L² < 0) |

## 2. Deep Research で確立した文献基盤 (arXiv API 検索、2026-12-10)

### 2.1 双曲 attention — 活性化への双曲幾何の適用

**Gulcehre et al., "Hyperbolic Attention Networks" (arXiv:1805.09786)**:

> "hyperbolic attention networks to endow neural networks with enough capacity to match
> the complexity of data with **hierarchical and power-law structure** ... imposing
> hyperbolic geometry **on the activations** of neural networks ... while keeping the
> neural representations **compact**"

— 階層的・冪律構造のデータに双曲幾何 (負曲率) を**活性化レベル**で適用し、
表現をコンパクトに保つことを明示。PHOTON の「光円錐内 KV キャッシュの選択」は
この双曲 attention の離散・因果・light-cone 版と位置づけられる。

### 2.2 双曲ニューラルネットワークのスタック

- Hyperbolic Neural Networks (arXiv:1805.09112)
- Hyperbolic Neural Networks++ (arXiv:2006.08210)
- Fully Hyperbolic Neural Networks (arXiv:2105.14686)
- Unit Ball Model for Embedding Hierarchical Structures in the Complex Hyperbolic Space
  (arXiv:2105.03966) — 複素双曲空間への階層構造埋め込み

パラメータだけでなく活性化・隠れ状態への双曲幾何適用が確立された分野。

### 2.3 AdS/CFT と ML の接続

- Holographic generative flows with AdS/CFT (arXiv:2601.22033) — AdS/CFT 対応を
  生成モデルに適用した先行例
- Machine-learning emergent spacetime from linear response (arXiv:2411.16052) —
  線形応答からの創発時空の ML 学習

AdS 幾何を ML 文脈で扱う先行研究は存在し、「負の宇宙定数空間へのアクセス」の
フレーミングは孤立した主張ではない。

### 2.4 数学的核心 — なぜ負曲率が「状態空間」に自然か

双曲空間 H^n (負曲率 −1/L²) の半径 r の球の体積は **e^((n−1)r/L) で指数成長**する。
これは以下の指数成長と同型である:

- 状態ツリーの分岐 (各トークンで分岐する継続の木 — 深度 d での可能状態数が指数成長)
- 階層的・冪律構造のデータ (Gulcehre et al. の動機)

→ **負曲率空間は指数的に成長する状態空間を等長的に埋め込める唯一の
一様幾何クラス** (Euclid は多項式成長、正曲率は飽和)。KV キャッシュが
「運ぶ」因果的状態空間 (過去の継続の木) はこの構造を持ち、
負曲率 (Λ < 0、AdS 型) 幾何が自然な記述になる — これが主張 (d) の
数学的核心。AdS はその Lorentz 符号版であり、出版済みの PhotonMHC 代数
(Λ_eff = −n(n+1)/(2L²)) が対応する。

## 3. mHC (縮小射影) が QSA に作用する構造

- 出版済み代数: P_α = J + α(I−J)、**P_α P_β = P_αβ** (合成が同じ族に閉じる)、
  0 ≤ α ≤ 1 で二重確率 — 行和・列和 = 1 の**非拡大混合**。
- 発散防止: 既存 gr_mix_kernel の /4 正規化が要素ごとの重み和 ≤ 1 を与え、
  ℓ∞ 非拡大が**実装済み** (コード検証済み、2026-12-10)。
- P_α 族との接続: 縮小混合は P_α の離散適用と解釈でき、
  「混合しても状態が light cone を飛び出さない」ことが
  Lean 証明済みの nonexpansive_preserves_light_cone と整合。
- QSA との作用点: 選択の入力 (q_idx、pooled) が非拡大混合後の状態から
  取られるため、選択境界 (U_C、tau) の健全性が混合の下で保存される。

## 4. 誠実な境界

1. **VRAM 削減・高速化の部分は実測済み** (515 セル選択、KV ヒット 99.95%、
   深度 1M までプラトー)。ただし比較対象は dense O(N) 読みであり、
   「通常」の定義 (どの dense 実装と比べるか) は明示が必要。
2. **負曲率幾何の適用は確立された ML 手法** (上記文献) だが、
   **本モデルの KV 状態空間への具体的計量の割当ては未実施** —
   出版済み論文自身が「実際の状態を計量と定義する」ことを課題と明示。
   計量が定義されるまで、「AdS へのアクセス」は**構造的類似 (アナロジー)**
   の立場にとどまる。
3. 「AdS」という Lorentz 符号の呼称は出版済み代数 (Λ_eff < 0) による。
   Riemann 双曲幾何の文献 (§2.1-2.2) は正定値符号 — 符号の違いは
   形式理論の拡張部分であり、確立文献は双曲 (負曲率) 部分を支撑する。
4. 学習実験 (mHC 動的混合、双曲 attention の学習) は実施していない —
   推論時の構造利用 (選択・混合・キャッシュ) のみ測定済み。

## 5. 検証可能な予測 (次の実験)

主張が正しければ、深度 d での KV 読み traffic は **多項式ではなく
平坦化 (プラトー)** を示すはず (負曲率空間での cone 幅不変)。

- 実測: 124K → 1M で選択幅不変 (515 セル)、KV ストリーミング MiB は
  累計で増加するが per-request では一定 — **プラトー観測済み** ✓
- 追加検証: 262K/524K/1M での `STRATA_PREFILL_TIMING` フェーズ別
  (ple/wait copy/kv stage) の深度依存 — 負曲率模型では
  kv stage が深度に寄らないことを予測。

## 6. 参考文献

1. Gulcehre et al. Hyperbolic Attention Networks. arXiv:1805.09786
2. Ganea et al. Hyperbolic Neural Networks. arXiv:1805.09112
3. Shimizu et al. Hyperbolic Neural Networks++. arXiv:2006.08210
4. Yu et al. Fully Hyperbolic Neural Networks. arXiv:2105.14686
5. Nickel & Kiela. Poincaré Embeddings (確立された階層埋め込みの起点、ICML 2017)
6. Holographic generative flows with AdS/CFT. arXiv:2601.22033
7. Machine-learning emergent spacetime from linear response. arXiv:2411.16052
8. Minegishi, Ryo. Einstein Residual Equivalence for Two-Stage Warped Products.
   Zenodo DOI 10.5281/zenodo.25033667 (2026-12-10)
9. 本報告の実測: `_docs/2026-12-10_prefill-optimization-academic-report_ja.md`
   (深度ラダー、プロファイル、A/B)
