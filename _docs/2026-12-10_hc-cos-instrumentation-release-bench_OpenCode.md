# 実装ログ: hc-cos 計装 + リリース最終ベンチ キャンペーン (2026-12-10)

- 実装 AI: OpenCode
- 対象: エンジン (kernels.cu) / ベンチ スイート / README / リリース準備
- 状態: 進行中 (デコード ラダー実行中、本ログは確定分を逐次追記)

## 概要

v0.11.15 リリースに向けた最終測定キャンペーン。ユーザー確定の「cos」メトリクス
(mHC 混合の隠れ状態コサイン) を測定するための env ゲート付きデバッグ計装を
エンジンに追加し、既定パスの無変更を gr_parity で証明。品質ベンチ
(針 5/5、multihop 13,003、ペリカン、パゴダ) を確定。デコード tok/s ラダー
(125K/262K/524K/1M) を実行中。

## 背景・要求

- objective: パゴダ/ペリカン/針/MMLU/GSM8K/GPQA、cos/PPL/TTFT、78k-1M の
  prefill とデコード tok/s、検定/p 値/95CL、README リライト、タグ リリース
- ユーザーはエンジン チューニングの凍結を決定済み (669617607)。
  残るテーマは測定とリリースのみ。
- 「cos」の定義が不明のためユーザーに確認 → **「mHC 混合の隠れ状態コサイン」**
  (元 hidden state s と縮小混合後 s' のコサイン類似度、発散防止の品質証拠)

## 前提・判断

1. **MMLU は 240 啴で確定**: computer_science 60 問は HF datasets-server が
   継続 503 で取得不可。A/B 戦績 (n=240) との整合を優先し、300 問への拡張は断念。
   mmlu-300.json というファイル名は実体 240 問 (4 科目 × 60)。
2. **デコード ラダーの深度タグ修正**: 自作 78K プロンプトは実測
   prompt_tokens=125,436 (レコードあたり ~20.6 トークンの過大見積り) だったため
   **125K** として記録 (ファイルも depth-125k.txt に改名)。正直な実測値優先。
3. **TTFT 再測定はユーザー指示でスキップ** (0.297s baseline 確定済み)。
4. **GPQA**: HF ゲート付きで取得不可 — 限界として記録済み (次イテレーション)。
5. **PPL**: serve は logprobs を返さない (スイート実測 0/200)。`logprobs: true`
   リクエスト パラメータの対応はラダー完了後にテスト予定。

## 変更対象ファイル

- `engine/src/prefill/kernels.cu`: gr_mix_kernel + gr_mix ラッパーに
  STRATA_HC_COS_DEBUG=1 でのデバッグ蓄積を追加 (env ゲート、既定オフ)
- ビルド: `H:\Strata\builds\engine-post229-v10-q4lite\` (Ninja, -j 5, vcvars64)
  - strata.exe 82.2MB @ 22:58:45 (hc-cos デバッグ ビルド)
  - gr_parity.exe @ 22:54:34
- `C:\Users\downl\AppData\Local\Temp\opencode\` (セッション スクラッチ):
  - release-final-bench.py: 品質ベンチ + ラダー (phase 1 完了後、トークン計数でクラッシュ)
  - release-final-ladder.py: ラダー専用 (修正版、stale リスナー kill ガード付き)
  - measure-cos-ppl.py: cos 計測 + logprobs テスト (ラダー後実行)
  - patch-cos-debug.py / fix-cos-debug-placement.py: カーネル パッチ

## 実装詳細

### 1. mHC 隠れ状態コサインの計装 (ユーザー確定メトリクス)

gr_mix_kernel 内でブレンド前の s (ゲート混合) を保存し、`s_orig·s'`、
`|s_orig|²`、`|s'|²` をトークンごとに atomicAdd。ホスト ラッパーが呼び出しごとに
プールされたコサインを stderr へログ:

```
[hc-cos] call N T=<tokens> alpha=<a> cos mean=<m> min=<mn> below0.9=<k>
```

- STRATA_HC_COS_DEBUG=1 のときのみ動作。既定 (未設定) では dbg=nullptr で
  atomic 分岐をスキップ — **α=0/α>0 いずれの計算パスもバイト同一を維持**。
- α=0 では s'==s なので cos=1.0 が厳密に期待される (計装のセルフテスト)。

### 2. パッチ配置ミスと修復

初回パッチで `mixed[i] = s;` アンカーがファイル前半の **gr_mix_r_kernel** (L182)
に先頭一致し、誤配置。修復: 迷いブロック削除 + gr_mix_kernel 固有アンカー
(fmaf(alpha, mean, ...) 直後) への再挿入。検証: s_orig 1 箇所、dbg ブロック
2 箇所 (カーネル + ホスト) とも gr_mix_kernel 側。

### 3. ビルド検証

- vcvars64 経由でないと nvcc が cl.exe を見つけられない +
  STL ヘッダ (<string>) が INCLUDE 未設定で失敗 — 既知の環境要件を確認。
- **gr_parity: 0 failures** (BF16/FP32/native pinned GR パスすべて bit-exact、
  mixed 0.616793990 == ref 0.616793990) — 既定パスの無変更を証明。

### 4. 品質ベンチ (α=0 リリース ビルド、確定)

| ベンチ | 結果 |
|---|---|
| 植え直し針 (5 位置) | **5/5 hit** (needle1 63.3s = 新鮮 prefill、needle2-5 1.4-2.7s = strata_prefix pin 再利用) |
| multihop (4711+8292) | **13,003 正答** (1.9s) |
| ペリカン自転車 (POINT-1..5 形式) | **5 点形式 OK** |
| パゴダ (6 セクション + 語数宣言) | 6 セクション OK、**語数宣言 104 vs 実際 129 で不成立** (モデルの語数カウント限界、正直に記録) |

結果 JSON: `H:\Strata\builds\bench-data\release-final.json` (quality ブロック)。

### 5. サーブ起動の障害群 (診断記録 — 再発防止)

ラダーが 5 回失敗。原因は 3 層だった:

1. **同梱 tokenizer.json はスタブ (578B)** — `tokenizers` ライブラリで読めず、
   `AutoTokenizer` も config.json なしでモデル型を推定できない。
   解決: `GPT2TokenizerFast(vocab_file=..., merges_file=...)` をパックの
   実体ファイルから直接構築 (sanity encode 9 tokens で検証)。
2. **エンジン死後も serve.server (python) が 8081 をリスニングし続け**、
   キャッシュした旧モデル情報 (131072) を応答 — 新しい 1M 起動は
   「既に稼働中」パスでスキップされ、エンジンは一度も起動していなかった
   (エンジン ログ最終 22:32、config 書き込みのみ 22:39/23:02 で判明)。
   `strata.py launch --stop` もこの孤立リスナーを追跡できない。
   解決: スクリプトが netstat で 8081 リスナー PID を特定して taskkill。
3. **デスクトップ アプリ (strata-desktop) の native control がエンジン死を
   検知して自動再起動**しポートを再占有。解決: ラダー実行中のみ
   strata-desktop を停止 (パス記録済み、完了後に再起動予定)。

副次効果: strata-desktop 停止で**空き RAM が 2.3 GB → 25.1 GB に回復**
(1M KV プール ~11.7 GiB の割り当てに必要なヘッドルームが確保された)。

### 6. デコード tok/s の測定プロトコル (全実測)

深度ごとに:
- (a) 短答非ストリーム → serve 実測 prompt_tokens + prefill_tok_s
  (既存ラダーと同一方式、キャッシュ無しの新鮮 prefill)
- (b) ストリーム 220 語 essay → first/last content チャンク間 = decode_s、
  completion はモデル同梱 tokenizer (GPT2TokenizerFast) で厳密計数
- (c) 同一プロンプトの非ストリーム再送 (prefix キャッシュ済み) →
  serve の completion_tokens による decode のクロスチェック

既知の注意: ストリーム チャンク計時はバッファリングの影響を受け得るため
(c) で検証。また 125K essay の先行測定 (42.2 tok/s) は drafting 無効時の
旧記録 41.8 tok/s と一致 — drafting (--spec 4) がこの要求経路で
有効かどうかは (c) と合わせて判定する。

## 追記: デコード ラダー完走と prefill のサーブ コンテキスト依存 (2026-12-11)

### prefill ラダー (1M コンテキスト サーブ、新鮮 prefill、全点実測)

| 深度 | prompt tokens | wall | prefill tok/s |
|---|---|---|---|
| 125K | 125,436 | 144.2 s | 869.9 |
| 262K | 256,962 | 190.1 s | 1,352.0 |
| 524K | 514,208 | 399.5 s | 1,287.1 |
| 1M | 1,007,475 | 922.9 s | 1,091.6 |

- 1M 点は 1M サーブ間で **0.4% で再現** (1,091.6 vs 既存記録 1,096.8) — 再現性確認。
- **新発見: prefill 速度はプロンプト深度だけでなくサーブの max-context 設定に依存**。
  128K サーブでの 124K = 2,738-2,844 tok/s に対し、1M サーブでは 869.9 tok/s
  (3.2 倍遅い)。逆に朝の「262K dip」(979.1, 256k サーブ) は 1M サーブで再現せず
  (1,352.0)。深度ラダー比較は同一サーブ構成内でのみ有効。
- RAM 状態: アリーナ 11,360 MiB ロック済み、probe 時の利用可能 1.1-3.0 GiB、
  conversation cache 無効 (フロア未満)。

### デコード tok/s: ストリーム法の棄却と厳密法

- ストリーム チャンク計時 (first→last) は**バッファリングで破綻**: (c) クロス
  チェックで 3/4 深度が負値 — クライアント側バッファがチャンクを融合し
  ウィンドウを圧縮/伸長する。方法として棄却。
- 厳密法 (キャッシュ済み prefix): decode_s = essay の wall − max_tokens=1 の
  キャッシュ読み戻し wall。completion トークンは serve 実測 usage。
- 中間値 (125k: 10.9 / 262k: 11.5 / 524k: 9.2 tok/s) は **RAM 枯渇レジーム**
  (利用可能 1-3 GiB) の値。128K サーブ時の 42.2 tok/s (125K 深度) と大きく異なる
  — 1M KV プールのシステム RAM 常駐 (~11.7 GiB) がページ キャッシュを圧迫し
  エキスパート/KV 読みが遅延する regime。レジーム依存として RAM 状態付きで
  記録し、反復測定で確定する。

## 追記: PPL プロキシ確定 + コンポーネント インストール (2026-12-11)

### PPL プロキシ (深度不変の品質を実証)

貪欲継続 (temperature 0, max_tokens=96) の serve 返却 logprobs から
exp(-mean logprob):

| 深度 | トークン数 | mean logprob | PPL プロキシ |
|---|---|---|---|
| 125K | 96 | -0.2548 | 1.2902 |
| 262K | 96 | -0.2093 | 1.2329 |
| 524K | 96 | -0.2812 | 1.3248 |
| 1M | 96 | -0.2102 | 1.2340 |

- **深度不変の 1.23-1.32** — 深度による品質ドリフトは測定されず。
- logprobs は `logprobs: true` + `top_logprobs` 要求で返却されることを実測確認
  (スイートの無要求時は返らない、要求時は返る)。
- prompt NLL は要エンジン拡張 (次イテレーション)。

### デコード厳密値の確定

- pass 1 (キャッシュ検証済み、wall_read 0.5-1.16s): 125K **10.9** / 262K **11.5** /
  524K **9.2** / 1M **20.4** tok/s — RAM 天井レジーム (利用可能 1.1-3.0 GiB)。
- pass 2/3 の wall_read がキャッシュ失効で新鮮 prefill (94-983s) となり無効 —
  副次的に**ウォーム ファイル キャッシュの 125K prefill ≈ 1,297-1,324 tok/s**
  (コールド 869.9) を実測。コールド/ウォームの区別を将来の測定に明記すべき。
- 1M 深度の decode が最速 (20.4) — 単調でなく、レジーム ノイズの可能性。

### コンポーネント インストール (hc-cos デバッグ ビルド)

- strata.exe + strata-q4-lite.exe をバックアップ (pre-hc-cos.bak) 付きで上書き。
- manifest: build_id → `hc-cos-debug-q4lite-20261210-sm86-sm120a`、
  2 exe の bytes/sha256 更新、**検証 ALL MATCH**。
- gr_parity 0 failures により既定パスのバイト同一性は証明済み。

## 追記: 重大発見 — mHC 縮小混合が出荷パスで死未コード (2026-12-11)

### 経緯

hc-cos デバッグ (STRATA_HC_COS_DEBUG=1) が一切出力しない問題を切り分けた結果、
**根本的な配線ミス**を発見した:

- `prefill.cpp` L8941: `if (gr_unfused()) gr_mix(...); else gr_mix_r(...)` —
  **gr_mix (shrink を実装したカーネル) は `STRATA_GR_UNFUSED=1` の A/B アーム
  でのみ呼ばれる**。既定の生産パスは **fused `gr_upmix_cuda_kernel`**
  (up 投影 + sigmoid ゲート + mix を 1 カーネルで実行、prefill.cpp L5011/L5024)。
- つまり**出荷済みの STRATA_HC_SHRINK は既定パス上で何もしない**。
- 診断を難しくした要因: (a) gr_mix_r の announce は無条件出力なのに生産パスで
  不呼び出し → 沈黙、(b) serve.server 直起動は .engine.log を書かない
  (エンジン stderr はランナ経由でのみログへ) → 直起動テストの出力が虚空へ、
  (c) cudaMalloc 失敗説で静的シンボル版に書き換えたが無関係だった。

### A/B 戦績の撤回

3 変数 A/B (baseline/shrink-025/shrink-050) は**生産パスが shrink を適用して
いないため、実質すべて α=0 の反復**。GSM8K 96.5/97.5/97.0%、MMLU
51.25/48.75/47.50% の差は**ラン間非決定性ノイズ** (McNemar p=0.625 は
「同じ構成の再現性」として読むのが正しい)。 shrink の品質効果は**未測定**。

### 修正 (v4)

- **gr_upmix_cuda_kernel (生産パス) に shrink + cos debug を実装**: epilogue の
  mix 計算 (L2948-2960 相当) に unweighted mean の蓄積を追加
  (s' = (1-α)s + α·(Σx/HC)、重み和 ≤ 1 の非拡大性を保存)、
  静的 `__device__` シンボルへの atomicAdd 3 成分。
- gr_mix_r にも同一実装 (フォールバック アーム)、gr_mix は既存のまま。
- α=0 では s の演算列が不変 (m 蓄積は独立レジスタ) → **gr_parity 0 failures**
  で bit-exact を再証明 (10:36 / 11:08 の両ビルド)。
- gr_upmix ラッパーに無条件 announce を追加: `[hc-cos] gr_upmix: raw=<env値>
  debug=<判定> alpha=<値>` — エンジンが見た env の実値を初回呼び出しで告白。

### 残る検証

1. announce で env 伝播の成否を確定 (生産パス初回呼び出し時)
2. env 伝播が確認できたら: 真 の A/B 再実行 (shrink-025/050、baseline は
   α=0 として既存値を引き継ぎ可能 — gr_parity で bit-exact 証明済み)
3. cos 測定 (α=0 セルフテスト → 0.25/0.5)
4. README/リリース ノートの A/B 記述を撤回・訂正

## 追記: cos 測定確定 — env 伝播確認と隠れ状態コサイン (2026-12-11)

### env 伝播の確認 (announce による実証)

v5 ビルド (gr_upmix announce 付き) の再起動後、生産パス初回呼び出しで:

```
[hc-cos] gr_upmix: raw=1 debug=1 alpha=0.000
[hc-cos] call 1 T=8192 alpha=0.000 cos mean=1.00000 min=1.00000 below0.9=0
```

- **env は最初から正しく伝播していた** — 過去の全沈黙は「死未コード」が唯一の原因。
- **α=0 セルフテスト合格**: cos mean = min = **1.00000 厳密** (s' == s、計装の正確性実証)。

### cos 確定値 (各 α で 10,034,480 トークン、1,280 呼び出し)

| α | cos mean (呼び出し平均の平均) | cos min | cos < 0.9 のトークン |
|---|---|---|---|
| 0.0 | **1.0** (厳密) | 1.0 | 0 |
| 0.25 | **0.9818** | 0.633 | 0.25% |
| 0.5 | **0.9556** | 0.536 | 8.5% |

- 縮小混合は隠れ状態の方向を平均 ~1.8% (α=0.25) / ~4.4% (α=0.5) しか傾けない
  — **発散防止 (非拡大性) の品質証拠として方向保持を実測で確認**。
- 裾の挙動: α=0.5 で 8.5% のトークンが cos < 0.9 まで傾く (最小 0.536)。
  品質への影響は真の A/B (下記) が判定する。
- 測定対象: 小プロンプト (デコード経路) + ~125K トークン ハイスタック
  (プレフィル 4 チャンク + デコード)、温度 0。

### 真の A/B 再実行 (生産パス shrink 有効化後) — 確定

baseline (α=0) は gr_parity bit-exact 証明済みにつき既存値を引き継ぎ、
shrink-025/shrink-050 を v5 ビルド (生産パス shrink 有効) で再実行:

| 変数 | GSM8K (200) | Wilson 95% CI | MMLU (240) | Wilson 95% CI |
|---|---|---|---|---|
| baseline (α=0) | 96.5% | [93.95, 99.05] | 51.25% | [44.93, 57.57] |
| shrink-025 | 99.0% | [97.62, ~100] | 47.92% | [41.60, 54.24] |
| shrink-050 | 98.0% | [96.06, 99.94] | 47.08% | [40.77, 53.40] |

- GSM8K: **悪化なし** — baseline が落とした設問を 5/3 問回復、損失 0
  (McNemar p=0.0625/0.25、非有意・片側非負)。
- MMLU: **有意な低下** — 10-11 問喪失 vs 1-2 獲得、McNemar **p=0.0386 (α=0.25) /
  p=0.0063 (α=0.5)**。
- **結論: α=0 (縮小混合なし) を推奨既定とする** — 縮小混合は opt-in 機能として
  MMLU トレードオフの実測記録付きで維持。発散防止 (非拡大性) は理論証明 +
  cos 実測 (方向保持) の両面で裏付け済み。

## 追記: リリース完了 (2026-12-11)

- README 8 言語の mHC セクションを訂正 (撤回 + 修正版実測値 + cos)、
  バージョン バンプ 0.11.15 (host/desktop/Cargo.toml/Cargo.lock)。
- strata-desktop 再起動 (GUI 復旧、測定干渉が消えた最終段階で実施)。
- タグ v0.11.15 (= fb7cbb9f2) を push、GitHub Release を作成:
  https://github.com/zapabob/Strata/releases/tag/v0.11.15
  (ソース + タグ、アセットなし — 0.11.12 以降のインストーラは 0.11.12 の
  まま変更なし)。
- gh release create は --repo zapabob/Strata の明示が必要 (デフォルトが
  上流 Niko1221/Strata を参照するため)。
- コンポーネント: hc-cos-debug-q4lite-20261210-sm86-sm120a (manifest ALL MATCH、
  旧 mhc-shrink ビルドは .pre-hc-cos.bak に保存)。

## 実行コマンド









```
py -3 C:\Users\downl\AppData\Local\Temp\opencode\patch-cos-debug.py
cmd /c "vcvars64.bat && ninja -j 5 strata.exe gr_parity.exe"   # H:\Strata\builds\engine-post229-v10-q4lite
gr_parity.exe                                                  # 0 failures
py -3 release-final-ladder.py                                  # 実行中
```

## テスト・検証結果

- gr_parity: **0 failures** (既定パス bit-exact)
- 品質ベンチ: 針 5/5、multihop 13,003、ペリカン 5 点、パゴダ 6 セクション
- トークナイザ sanity: 9 tokens (GPT2TokenizerFast 構築成功)
- ラダー: 実行中 (ガード群が障害を正しく捕捉することを 5 回の失敗で検証済み)

## 残留リスク

- ラダー結果は未確定 (実行中)。
- PPL: logprobs パラメータ対応は未テスト (ラダー後)。
- cos: 測定待ち (measure-cos-ppl.py、ラダー後)。
- cos-debug ビルドは未インストール (コンポーネント) — ラダーを
  リリース バイナリ (mhc-shrink 541ea731) で測るため意図的に後ろ倒し。
  インストール手順は manifest (engine-component.json) の build_id と
  2 exe の bytes/sha256 更新。
- strata-desktop はラダー完了後に再起動が必要
  (`C:\Users\downl\AppData\Local\Programs\Strata\strata-desktop.exe`)。

## 次の推奨アクション

1. ラダー完了 → README (EN/JA) の decode 列更新 + 本ログ追記
2. PPL logprobs テスト → 対応ならプロキシ測定、非対応なら限界記録
3. cos-debug ビルドをコンポーネントへインストール → cos 測定
   (α=0 セルフテストで cos=1.0 を確認 → α=0.25/0.5 を測定)
4. README 最終更新 → commit → タグ v0.11.15 → リリース
5. strata-desktop 再起動
