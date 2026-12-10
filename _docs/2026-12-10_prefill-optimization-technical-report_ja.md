# Strata Qwen4-35B (v2-AD) 新鮮 prefill 最適化と測定基盤 — 技術報告

作成日: 2026-12-10 (日本語)
対象: `zapabob/Strata` v0.11.13 (commit `2a0597311` 時点の測定、v0.11.13 リリース済み)
測定者: OpenCode (GLM エージェント、本機での実測)

---

## 1. 概要

本報告は、RTX 5060 Ti + RTX 3080 の 2 GPU 構成で稼働する Qwen4-35B-A3B (v2-AD
Q4_K_M、trunk40 split + PLE) について、(a) 新鮮 prefill の深度スケーリング測定
(124K → 1M)、(b) `STRATA_PREFILL_TIMING` によるフェーズ別プロファイル、
(c) I/O モードとパイプラインの A/B、(d) prefix 再利用の実測、を通じて
prefill のボトルネックを特定し、設定レベルの最適化の採否を確定した記録である。

**主要な結論**:

1. 新鮮 prefill のボトルネックは **PLE (n-gram) テーブルの行読み 59.2% +
   転送待ち 15.9% = 75%** (フェーズ別プロファイルで確定)。
2. **QSA インデクサは 0.04%** であり、スコアラーの最適化
   (two-pass、F16/TC_V2 変種) はスループットに寄与しない。
3. 設定レベルの代替 (--ple-io mmap / ram、--prefill-pipe) は**すべて
   direct モードより遅く不採用**。direct モード ~2,790 tok/s が本機の構成。
4. **同一プロンプトの反復は prefix 再利用で 89-100×** (45-60s → 0.3-0.5s)
   — ただし conversation cache は空き RAM フロア (2,560 MiB) でゲートされる。
5. PLE ホット行の VRAM 常駐キャッシュが次のエンジニアリング項目
   (env フラグの範囲を超える実装)。

---

## 2. 測定環境

| 項目 | 値 |
|---|---|
| CPU / RAM | AMD Ryzen 5 4500 (6 コア) / 48 GB |
| GPU | RTX 5060 Ti 16 GB (sm_120a, CUDA 0) + RTX 3080 10 GB (sm_86, CUDA 1) |
| レイヤー分割 | 自動 (layers 0-17 CUDA0, 18-39 CUDA1)、合計 25.9 GiB VRAM |
| モデル | Qwen4-35B-A3B-Uncensored-v2-AD Q4_K_M (trunk40 split + PLE ~20.5B) |
| KV | int8、kv-resident 32,768、KV_ROT=1 |
| PLE | 160,003,584 行、`--ple-io direct` (既定) |
| エンジン | 0.11.10 コンポーネント (bias[b] 整合済みビルド、82.2 MB) |
| プローブ | PCIe host→device 2.9 GB/s (pcie_frac 0.08 まで自動適応) |

測定スクリプト: `H:\Strata\builds\depth-ladder.py` (起動→READY 待ち→1 prefill→
結果 JSON)、`send-depth.py` (稼働中 serve への送信)、`profiled-ab.py` (2 構成連続)。

---

## 3. デプス ラダー: 新鮮 prefill の深度スケーリング

同一構造のフィラー haystack (3 語/レコード、~3.63 文字/トークン) を
各深度で 1 回ずつ新鮮に prefill した実測:

| 深度 (設定) | 実入力トークン | wall | prefill tok/s | 正答 |
|---|---|---|---|---|
| 131K | 123,954-123,993 | 45.3-60.4 s | 2,053-2,844 | ✓ |
| 262K | 256,962 | 262.4 s | 979.1 | ✓ ("12500") |
| 524K | 514,208 | 358.2 s | 1,435.6 | "25001" (1 ずれ) |
| 1M | 1,007,475 | 918.5 s | 1,096.8 | ✓ ("49000") |

**観察**:

- 曲線は**非単調** (262K の dip)。3 点の恰好二次は極小値 d ≈ 363K を持ち、
  dip + 回復の構造を再現するが外挿は非物理的。
- 264K 以降は **~1,000-1,400 tok/s のプラトー** — 深度に対する大規模な
  崩壊は観測されない。
- **1M が本機の実用上限**: int8 KV ~11.7 GiB + モデル 11.5 GB + expert
  アリーナ 19.0 GB = 42.2 GiB / 48 GB。1.5M で 48 GiB 超過。

**方法論の教訓 (外部レビュー反映)**:

- 2 点からの非線形モデルの外挿は不可 (leave-one-out で ±70-116% の誤差を
  数値確認)。1M 実測が必須だった。
- 「線形係数が負 → N^1.5」の推論は不能: 切片なし 2 点あてはめで
  a < 0 ⟺ T(2N) > 4T(N) (a = (4T₁−T₂)/(2N))。真の N^1.5 なら 2.83× (<4)
  で両係数が正。負係数は近似不適合・測定条件差・常駐境界のいずれかを疑う。
- **最大コンテキスト設定と実入力長は分離して測定する**: コミット済みの
  131K/262K 比較 JSON は両方とも実入力 3,089 トークンで、decode 速度だけが
  64-75 → 17-32 tok/s と変化 (確保・常駐・ページングの構成効果)。

---

## 4. フェーズ別プロファイル (STRATA_PREFILL_TIMING)

124K prefill (123,988 トークン、GPU timeline 94,708 ms、wall 95,935 ms) の内訳:

| フェーズ | ms | 割合 |
|---|---|---|
| **ple** (n-gram 表の行読み) | **56,070** | **59.2%** |
| **wait copy** (転送待ち) | **15,080** | **15.9%** |
| gemm gate/up (MoE) | 8,359 | 8.8% |
| embed+steps | 1,896 | 2.0% |
| gdn | 1,743 | 1.8% |
| kv stage | 1,609 | 1.7% |
| qsa select | 1,528 | 1.6% |
| qsa attn / qsa proj / gdn recurrence | 各 ~1.0-1.2 s | 各 ~1.1-1.2% |
| その他 16 フェーズ | ~2,300 | ~2.4% |
| **qsa indexer** | **39** | **0.04%** |

**結論**: prefill の 75% が PLE 経路。QSA インデクサは最適化対象外
(two-pass スコアラーの効果上限は全体の 0.03%)。
ホスト側: chunk setup 0-313 ms、PLE 行の読み自体は host staging に計上。

---

## 5. I/O モードとパイプラインの A/B

PLE 行読みの実測 (エンジン警告より): `--ple-io direct` は
**1,291-1,728 rows/s ≒ 5-7 MB/s のランダム 4 KiB 読み** に落ちる
(シーケンシャル PCIe プローブ 2.9 GB/s とは別問題)。

| 構成 | 124K 新鮮 prefill | 判定 |
|---|---|---|
| direct (既定) | 45.3 s / 2,790 tok/s | ✅ **採用 (維持)** |
| direct + `--prefill-pipe 1` | 63.9 s / 1,940 tok/s | 不採用 (1.4× 遅化) |
| `--ple-io mmap` | 60.4 s / 2,053 tok/s | 不採用 (26% 遅い。40-100× は本機ストレージで非再現) |
| `--ple-io ram` + `--ram-keep-gib 24` | 起動不安定 ×3 | 不採用 (ロック テーブル 20.5 GB + アリーナ フォールバック + ウォッチドッグの相互作用、#1425/#2090 系) |

**採用判断**: direct モード維持。PLE 行読みの構造的最適化は
PLE ホット行の VRAM 常駐キャッシュ (設計書 §6) として次イテレーションへ。

---

## 6. prefix 再利用 (最大の実測レバー)

同一プロンプトの反復リクエストにおける conversation cache / pinned prefix の効果:

| ワークロード | 初回 (新鮮 prefill) | 2 回目以降 | 倍率 |
|---|---|---|---|
| 31,120 トークン反復 | 14.5 s | **0.46 s** (31,116 reused) | **31×** |
| 123,954 トークン反復 | 45.3 s | **0.49 s** (123,950 reused) | **89×** |
| 同一 haystack + 末尾のみ異なる質問 (`strata_prefix` pin) | 44 s/質問 | 9.4 s → **1.3 s** | **34×** |

- `strata_prefix` の正形式: `{"message": I, "chars": N}` または `{"tokens": N}`
  (top-level `enable_thinking` は jinja コンテキストに届かない — 下記 §8)。
- **ゲート**: conversation cache は空き RAM が 2,560 MiB フロアを下回ると
  無効化される (`conversation cache off: not enough free RAM to park
  conversations` を実ログで確認)。**長文脈運用時は空き RAM をフロア以上に保つ。**

---

## 7. bias[b] 整合 (light-cone 選択の正確性)

- 実装: デバイス状態が WeightTable の QSA index bias を借用 (null 可)、
  L1 クラスタごとの `max_bias[c]` を metadata 構築時に計算。
  seed の検証/ブロック スコア、L1 中心推定、exact pass を biased スケールに
  統一し、空間ボール境界は tau 比較前に max_bias[c] を折り込み
  (発行する境界と次ステップの Tier 0/1 prev_ub を一貫させる)。
- 単体確認 (qsa_parity 新セクション): 合成 bias +500 を「クラスタのドット
  スコアがほぼゼロで seed から遠いブロック」に配置 — 整合後の light-cone は
  biased dense top-K を**ゼロ偽陰性**でカバー、bias 持ちブロックは剪定を
  生き残り (513/2048 kept)、null-bias 経路は no-op。**全体 0 failures**。
- 現行モデルは indexer bias テンソルを持たないため serving は null を渡す
  (wired 挙動は不変)。

---

## 8. RULER 形式ペア評価 (light-cone OFF vs ON、非ゼロ回答条件)

- **針の検索: 両側 15/15** (36 リクエスト中 0 空) — ゲート起因の精度差なし。
- **multihop レイテンシ: OFF 3.58 s → ON 2.90 s、t=5.48、p=0.032、dz=3.16、
  CI [0.15, 1.21]** (n=3 で完了した唯一のタスク別検定)。
- multihop の重量和は 320 トークン窓に両側とも不達 (モデル レベルの挙動)。

**評価ハーネスの 2 つの失敗と修正** (将来の再現用):

1. **空回答**: thinking テンプレートが完了予算を消費。serve は
   `enable_thinking` を jinja コンテキストへ **`chat_template_kwargs` 経由でのみ**
   渡す (top-level は届かず、未定義 = thinking ON が既定)。
   修正: `"chat_template_kwargs": {"enable_thinking": false}`。
2. **haystack 欠落**: 針の質問プロンプトに haystack を含め忘れ
   (裸の質問 → モデルは正しく「アクセスできない」と回答)。v1 の 0/15 は
   この二重原因だった。修正: 針 = haystack + 質問 + `strata_prefix` pin。

---

## 9. セキュリティ強化とベンチマーク GUI (v0.11.13)

- **Benchmarks スクリーン**: host が結果レジストリを配信
  (`/api/benchmarks`、1 ファイル、2 ファイル間の対応統計 — プロセス内計算の
  対応のある t 検定 + Cohen's dz + 95% CI)、GUI で統計テーブル表示、
  JSON/CSV エクスポート。
- **host ヘッダ強化**: トークン保有ページに XFO DENY / CSP
  `frame-ancestors 'none'; object-src 'none'; base-uri 'none'` / nosniff /
  no-referrer / COOP same-origin。フォールバック ページと静的アセットにも
  同一セット、/v1 preflight に max-age。CORS 分離自体は既存どおり。
  guard テスト 6/6 合格 (HTTP レベルの強化テスト含む)。
- **デプロイ教訓**: エンジン exe を差し替えた場合はコンポーネント
  manifest の bytes/sha256 を必ず同時更新 (不一致でバリデータが
  再ダウンロードを試み、起動が拒否される)。

---

## 10. 実装上の教訓 (再発防止)

1. **launch フラグの妥当性は --plan で事前検証** (`--max-context` /
   `--prefill-pipe` / `--ple-io` は launch オプションではない —
   `--context` が正、ple-io は設定 JSON の "args" 経由)。
2. **直接起動した serve.server は `strata launch --stop` で止まらない** —
   ポート所有者を特定して kill し、解放を確認してから次の起動へ。
3. **カーネル/エンジン引数の追加は設定 JSON の "args" への hand edit**
   (二要素形式 `"--ple-io", "mmap"`)。ただし launch が flags から args を
   再構築すると hand edit は落ちる — 確実なのは serve.server 直接起動。
4. **新鮮 prefill の計測は serve ロード直後の冷えた状態で行う** —
   PLE ページ キャッシュと conversation cache の状態で rates が変わる。
5. **`#print axioms` 形式の公理監査はクロスプラットフォームで再現可能**
   (PhotonMHC: Linux 記録を Windows の同一コミット Lean 4.36.0 で再現、
   112 定理 = 106 標準公理 + 6 公理ゼロ、unexpected なし、sorry なし)。

---

## 11. 境界と次イテレーション

- PLE ホット行の VRAM 常駐キャッシュ: env フラグの範囲を超える実装
  (PLE 読み経路の変更)。de Sitter 応用設計書 §6 + §9 の境界論
  (選択一致 ≠ attention 一致、‖y−y_S‖ ≤ 2δ·V_max の射影効果) を要件に。
- QSA インデクサの two-pass スコアラー (`STRATA_SELECT_TWO_PASS=1`):
  実装済み・選択不変の境界証明付きだが、本機での prefill への寄与は
  0.03% (プロファイル確定) — スループット目的では不要。
- mHC 二重確率行列の発散防止設計 (非拡大性の証明スケッチ、学習不要の
  縮小混合バリアント) は `tests/hyper_photon/mHC_DoublyStochastic_
  DivergenceGuard_ja_2026-12-10.md` に記録。推論のみの A/B が可能な形。

---

## 12. 参照

- 実装ログ: `_docs/2026-12-09_lightcone-v23-qsa-wiring_OpenCode.md` (全測定の逐次記録)
- PR #8925 追記ドラフト: `_docs/2026-12-10_pr-8925-addendum-draft.md`
- 測定成果物: `H:\Strata\builds\depth-prompts\*.json`、
  `H:\Strata\models\bench-results\` (ruler-bias-*.json、pelican-*、pagoda-*)
- 関連設計: `tests/hyper_photon/BIAS_ALIGNMENT_NEXT.md`、
  `tests/hyper_photon/deSitter_Application_Design_ja_2026-12-10.md`、
  `tests/hyper_photon/mHC_DoublyStochastic_DivergenceGuard_ja_2026-12-10.md`
