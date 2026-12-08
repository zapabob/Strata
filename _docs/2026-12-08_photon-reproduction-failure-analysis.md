# フロンティア モデルでも PHOTON 論文の忠実な再現が失敗する 3 つの壁 (2026-12-08)

Gemini 4 Neon や GPT-6 Astra のようなフロンティア モデルに論文 (arXiv:2512.20687) を丸投げして忠実に実装させてもうまくいかないのは、実装力不足ではなく「プレスリリース水準の精度と変換を成立させる肝心の仕様が、論文に書かれていないから」である。論文ベースで素直に再現しようとすると、誰がやっても次の 3 つの壁に必ず当たる。

## 1. 変換時の隠れ状態マッチング崩壊

学習済み Transformer の隠れ状態を MSE やコサイン類似度で合わせるだけでは、層をまたぐごとに圧縮誤差が増幅してロジット分布が崩れる。海外の有志による変換検証 (OpenPHOTON の検証記録: medium.com/@j.tech.reveil/when-matching-hidden-states-isnt-enough-debugging-a-photon-conversion-and-releasing-openphoton-fed28d689c50) でも「隠れ状態を合わせるだけでは足りない」ことがそのまま問題になっている。

## 2. 論文に存在しない「選択的掘り下げ」

12 月 4 日の発表で説明されている「問いに関係する部分だけ細かい階層まで掘り下げる」(IT Leaders: it.impress.co.jp/articles/-/30079) という動的ルーティングは、ACL 2026 論文の静的チャンク圧縮 + RecGen には載っていない。Neon や Astra が論文通りに組むと、情報欠落が起きる静的圧縮の方を作ってしまい、精度が落ちる。

## 3. スケールとサービング前提の乖離

論文準拠のスクラッチ再実装 (Zenn: zenn.dev/chitako/articles/e76ce82919e39f) でも、小〜中規模では通常 Transformer より Perplexity が明確に劣化し、RecGen も実用品質に届かないと報告されている。さらに「約 10 倍」の数字は 100 万トークン・KV キャッシュ ヒット率 90%・B300×4 基というサービング条件込みの値である (ibl.ai 分析: ibl.ai/blog/fujitsu-photon-11x-faster-open-weight-models-what-the-benchmark-measured)。

## 結論

最上位モデルに論文を読ませて再現しても動かないという現象自体が、「実働している Kozuchi PHOTON の本体はピュアな論文 PHOTON ではなく、非公開の動的スパース KV 検索・変換アダプタ・サービング最適化を混ぜた別設計になっている」という見立てを強く裏付ける。

## Strata 実装への含意

Strata の v8/v10 実装 (photon_kv_hierarchy.hpp + hyper_photon_sidecar.hpp + photon_retrofit.hpp) が採るのは「論文の静的圧縮の素直な再実装」ではなく、(1) 厳密上界による偽陰性ゼロ保証 (dual-basis min(ub_raw, ub_fwht))、(2) 生保持スロット (retrieval tokens) による無圧縮経路の併設、(3) サービング前提 (VRAM 常駐 + NVMe スピル) を織り込んだ別設計である。これは上記の 3 つの壁への直接的な回答であり、photon-compression-theory-limits.md の 4 制約分析と整合する。
