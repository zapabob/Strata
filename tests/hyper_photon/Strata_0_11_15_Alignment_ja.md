# Strata 0.11.15 準拠のための一次資料調査

確認日：2026-12-11（日本時間）。GitHub の公開 API と commit 固定ファイルを読み取り専用で確認した。外部環境の変更、実機への接続、バイナリの導入、モデル実行、投稿・送信は行っていない。

**保持率1をHC保持の基準とする。** 本文では保持率をr、公開文書のshrinkage設定をβとし、`β=1−r` の対応を明記する。原資料の設定名・数値は保存し、要求値と実効値の双方を記録する。

以下の調査JSON・CSV・保存原文・統計スクリプトは、このパッケージのルートから `provenance/strata_0_11_15/` にある。`source_documents/` も同フォルダ内である。

## 1. 固定する版

| 項目 | 確認内容 |
|---|---|
| 対象リポジトリ | `zapabob/Strata` |
| タグ | `v0.11.15` |
| タグが指す commit | `fb7cbb9f2c88fa7f88040eedc33d44f9ef244240` |
| commit 日時 | 2026-12-11 04:21:44 UTC / 13:21:44 JST |
| リリース公開日時 | 2026-12-11 04:24:12 UTC / **13:24:12 JST** |
| API 上の状態 | `draft=false`, `prerelease=false`, `immutable=true` |
| Release assets | **0件**。ソース ZIP/TAR へのリンクと、リリース添付バイナリの一覧は区別する |
| 旧 pin | `351ad87a80efcfc61b0b55e25672bf9e017e2a57` |
| 旧 pin からの比較 | ahead 14 / behind 0。merge base は旧 pin と一致 |

GitHub の `target_commitish="main"` はタグの固定 SHA の代用にしない。本パッケージの計測契約と出典は上記40桁 commit へ固定する。

上流 `Niko1221/Strata` に対する同名 `v0.11.15` tag-ref と release-tag の GET はともに404だった。同じリポジトリの latest-release GET は成功し、`v0.2.29`（2026-12-08 06:29:11 UTC 公開）を返した。したがって今回の「0.11.15」は確認できた **zapabob フォークの版系列**として扱う。これは上流の版番号を書き換える指示ではない。

一次資料： [リリース](https://github.com/zapabob/Strata/releases/tag/v0.11.15)、[固定 commit](https://github.com/zapabob/Strata/commit/fb7cbb9f2c88fa7f88040eedc33d44f9ef244240)、[旧 pin からの比較](https://github.com/zapabob/Strata/compare/351ad87a80efcfc61b0b55e25672bf9e017e2a57...fb7cbb9f2c88fa7f88040eedc33d44f9ef244240)。取得した最小 metadata は上記provenanceフォルダの JSON に保存した。

## 2. 公開タグのソースと、導入済みエンジンの報告を分ける

比較で変更されたのは17ファイルで、README 群、技術ノート、4件のアプリ版番号ファイル、研究メモだった。**この比較の変更ファイル一覧には engine/ 以下の HC・QSA・KV 実装は含まれない。** 比較の完全な一覧は `old_pin_to_v01115_compare.json` にある。

一方、リリース本文と新しい実装ログは、Windows のローカルビルドツリーで次の作業を行ったと報告している。

- opt-in の `STRATA_HC_SHRINK` によるゲート付き混合の平均方向へのブレンド。
- `STRATA_HC_COS_DEBUG=1` による混合前後の隠れ状態コサイン計測。
- 当初 `gr_mix` にのみ配線されていた機能を、生産経路の fused `gr_upmix_cuda_kernel` に配線する修正。
- `gr_parity` の 0 failures、および修正版ビルドでのコサイン測定と品質 A/B。

この報告を、公開タグから直接コンパイルして独立再現した結果としては扱わない。報告された installed component の識別子は

```text
hc-cos-debug-q4lite-20261210-sm86-sm120a
```

である。文書は manifest の更新と `ALL MATCH` を述べるが、今回読んだ本文には **修正版 v5 の完全な executable SHA-256、対応する source commit、manifest 本体**がない。リリースの添付 assets も空である。公開タグの commit 同一性と、実験に使った executable の同一性は、現資料だけでは連結できない。

古い0.11.14サイクルには `21e96fd4c` という source 略識別子、`97909ac2...` / `c10315d5...` という binary hash の断片、86,157,312 bytes というサイズが記録されている。別の古い段落には `mhc-shrink 541ea731` とある。これらを新しい v5 の完全ハッシュとして補完・転用しない。

一次資料： [tag固定の計装・ベンチログ](https://github.com/zapabob/Strata/blob/fb7cbb9f2c88fa7f88040eedc33d44f9ef244240/_docs/2026-12-10_hc-cos-instrumentation-release-bench_OpenCode.md)、[tag固定のQSA技術検討](https://github.com/zapabob/Strata/blob/fb7cbb9f2c88fa7f88040eedc33d44f9ef244240/_docs/2026-12-09_lightcone-v23-qsa-wiring_OpenCode.md)。5件の資料は `source_documents/` に保存し、`document_manifest.json` に示す Git blob SHA と全件一致した。

## 3. 最初の A/B は撤回済み

リリースには当初の表と訂正後の表が両方残っている。後段の明示的な訂正によれば、初回は shrinkage が生産 fused 経路へ配線されていなかったため、名目上の3条件が実質的に baseline の反復だった。次の初回値を縮小混合の有効性・無害性の比較として用いない。

- GSM8K：96.5 / 97.5 / 97.0%。
- MMLU：51.25 / 48.75 / 47.50%。
- この初回比較の McNemar `p=0.625`。

訂正後の報告は以下である。表の成功数は公表された分母と百分率から対応する整数を得たもので、設問別回答を独立採点した値ではない。

| 条件 | GSM8K（200問） | MMLU（240問） |
|---|---:|---:|
| HC保持率r=1、β=0 | 193/200 = 96.5% | 123/240 = 51.25% |
| HC保持率r=0.75、β=0.25 | 198/200 = 99.0% | 115/240 ≈ 47.92% |
| HC保持率r=0.5、β=0.5 | 196/200 = 98.0% | 113/240 ≈ 47.08% |

報告は baseline を既存実験から引き継ぎ、修正版 v5 で shrink-025/050 を再実行したとしている。同じ問題・temperature 0 の paired design、GSM8K の回復5/3問と損失0問、MMLU の損失10/11問と獲得2/1問が述べられている。これらの集計値に対する exact McNemar の算術はそれぞれ `0.0625`, `0.25`, `0.03857421875`, `0.00634765625` と整合する。

ただし、設問別の JSON は公開本文ではローカル保存先への言及にとどまり、ここでは取得していない。未検証の paired record、実行条件、問題の選定方法などを、集計値の算術再計算だけで検証済みに変えることはできない。「この有限セットでは既存正答を失わなかった」と、一般的な非劣性の証明も区別する。

また原資料の **“Wilson 95% CI” とされた数値は Wald の正規近似に一致する**。例えば193/200の `[93.95,99.05]` は Wilson score interval ではない。`recompute_reported_statistics.py` は標準 Python のみで、訂正後の6比率の正しい Wilson score 95%区間と4組の exact McNemar を計算する。結果は `reported_statistics_and_checks.json` と同名 CSV にある。初回の撤回済み A/B は計算対象に含めていない。

```bash
python provenance/strata_0_11_15/recompute_reported_statistics.py
```

## 4. HC保持率1と、release設定の対応

**利用者向けの保持率r=1を元のHC動作の基準**とする。リリース文書の `STRATA_HC_SHRINK` は平均への混合量なので **β=1−r** と書き分ける。報告された作用は、ストリーム数をCとして

\[
s_{\mathrm{HC}}=\frac1C\sum_c\sigma(g_c)x_c,\quad
\bar x=\frac1C\sum_c x_c,\quad
s_r=r\,s_{\mathrm{HC}}+(1-r)\bar x.
\]

したがって係数と総和は

\[
w_c=\frac{r\sigma(g_c)+(1-r)}C,\qquad
\sum_cw_c=r\frac{\sum_c\sigma(g_c)}C+(1-r)\le1
\]

となる。β表示では総和は `(1−β)Σσ(g_c)/C+β` であり、古い技術ノートの `+alpha/HC` は全ストリームを足した式として `+β` に訂正する必要がある。係数が非負で総和が1以下なら、各成分の出力絶対値は入力ストリームの同成分の最大絶対値で抑えられる。

このゲート付きreadoutと平均のブレンドは、Leanの正方行列

\[
P_\alpha=J+\alpha(I-J)
\]

そのものではない。**r=1が通常のHC baseline**で、原資料の設定ではβ=0に対応する。Leanでもα=1は恒等写像だが、ゲート付きreadoutと同一の写像にはならない。平均保存、等方的な偏差収縮、正方行列の逆元に関するLean定理を、そのまま実行経路へ付け替えてはならない。r=0は平均readoutの端点であり、HC全体を無効化したモデルではない。

対応は `r=1/.75/.5 ↔ β=0/.25/.5` である。公開文書の式を根拠に、環境変数そのものの `STRATA_HC_SHRINK=1` をnative baselineとは記載しない。またログの `raw=1 debug=1 alpha=0.000` はdebugフラグと混合係数の別々の値であり、`raw=1` を保持率の実効値として読み替えない。実行バイナリでこの対応を確かめる条件を計測契約に含める。

動的ゲートではJacobianに `Dg` に由来する項が入る。係数の点ごとの総和条件は、そのまま任意の二入力間のLipschitz非拡大性ではない。計量計測では `gates fixed` の条件付き写像と、ゲートを再評価するnative写像を区別する。

## 5. コサイン実験の条件と解釈

新しいログの確定節は次の条件を報告する。

| 項目 | 報告内容 |
|---|---|
| 経路 | production fused `gr_upmix_cuda_kernel` |
| 計装 | `STRATA_HC_COS_DEBUG=1`、生産経路 announce で環境変数を確認 |
| 条件 | 保持率r=1, 0.75, 0.5（設定β=0, 0.25, 0.5） |
| 規模 | 各条件で10,034,480 token observations、1,280 calls |
| ワークロード | 小さいpromptのdecodeと、約125Kトークンhaystackの4 prefill chunks＋decode |
| 生成 | temperature 0 |
| 平均の集計 | **呼び出し平均の平均**。token数で加重した平均とは記載されていない |

| HC保持率r | 設定β | 報告 cos mean | cos min | cos<0.9 の比率 |
|---:|---:|---:|---:|---:|
| 1 | 0 | 1.0 | 1.0 | 0 |
| 0.75 | 0.25 | 0.9818 | 0.633 | 0.25% |
| 0.5 | 0.5 | 0.9556 | 0.536 | 8.5% |

これらは方向の類似度の報告である。`1−cos` を角度の百分率と呼ばず、コサインが高いことからノルム収縮、一般的な Lipschitz 定数、Einstein 残差、曲率を証明したとは扱わない。呼び出し・層をまたぐ観測数を、独立な一千万標本や一意の本文トークン数とも解釈しない。

r=1（β=0）の自己比較が1になることは有用な計装対照だが、全経路・全入力の観測完全性は別途確認する。`gr_parity` の0 failuresも一次資料の有限試験報告として記載し、今回新たに確認した全実行の bit-exact 証明とは呼ばない。

## 6. Fisher・Jacobian・KV計測へ反映する条件

今回のrelease準拠で増やすべき trace 情報は、公開tag/SHAと実行binary/manifestの識別、実際に選ばれた fused/unfused path、要求・実効保持率rとβの対応、環境変数の原値、debug設定、各記録の層・pass・call・token位置、ゲート・混合前後の状態、および集計重みである。コード位置を捕捉しただけで対象の経路が実際に呼ばれたとは判定しない。

生成実験のtemperature 0と、Fisher評価用の確率分布を分ける。正の温度 `T>0` における `p=softmax(raw_logits/T)` を、固定した入力・継続・摂動の下で評価する。CPUへの入力はraw logitsとし、温度除算は一度だけ適用する。固定分割と正確なtailでは、同じTで `q_b=T*logsumexp(raw_logits[group]/T)` を計算すれば、消費側の `softmax(q/T)` が分割後の確率になる。T≠1でraw logitsのlogsumexpを先に取る方法とは異なる。Greedy生成の選択や、選択された96トークンのlogprobだけでは、全モデル期待値のFisherを構成できない。

リリースの PPL proxy はgreedy continuationのlogprobに基づく報告で、prompt NLL は未測定と明示されている。これをheld-outのperplexityや、深度に関して品質・幾何が不変である証拠へ読み替えない。深度別速度もserveの最大context・RAM・prefix cache状態に依存すると報告されており、速度曲線からワープ尺度や負曲率を直接同定しない。

HC-off比較は追加しない。baselineはr=1のHCを保持したnative経路、βは独立したopt-in介入として扱い、観測off/onの出力同一性と完全な摂動stencilを確認する。今回のCPUコードで検証できるのは、この契約と既知の対照・数式であり、未取得のinstalled binaryによる実モデル曲率ではない。

## 7. 文書の更新履歴に残る未訂正部分

公開tag内でも、古いQSAノート末尾やPR addendumには撤回前の A/B が残っている。新しい計装ログにも、後から確定した項目について末尾の古い「測定待ち」欄が残る。今回の判断では、明示的な撤回と修正版 v5 の確定節を優先し、同じrelease本文に初回表が残っている事実を台帳に記録した。

結論として、0.11.15準拠の改訂では **公開ソースへ固定した計測差分**と**別途報告された実機測定**を並べ、相互の同一性が未確認の部分を明示する。それにより、最新報告を取り込みながら、形式証明と実モデルへの適用条件を保てる。
