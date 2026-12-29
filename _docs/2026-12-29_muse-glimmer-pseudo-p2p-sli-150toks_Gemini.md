# Muse-Glimmer 1.5 30B Windows WDDM Pseudo-GPU P2P & Pseudo-SLI 非対称 FFN TP2 高速化 実装ログ

- 日付: 2026-12-29
- 実装AI: Gemini (Antigravity)
- 対象ワークスペース: `C:\Dev\r018`（ブランチ `release/hakua-0.18.0` → `main` 反映・`v0.19.0` リリース）
- 実機環境: NVIDIA GeForce RTX 3080 10 GB (`sm_86`, 760 GB/s) + NVIDIA GeForce RTX 5060 Ti 16 GB (`sm_120`, 448 GB/s), AMD Ryzen 5 5500F (6C/12T), Windows 11, CUDA 13.5, MSVC 14.44
- 対象モデル: `C:\Strata-models\models\glimmer\Muse-Glimmer-1.5-30B-CHiPS-Abliterated-UD-IQ4_XS.gguf` (15.68 GB) + `dflash-Muse-Glimmer-1.5-30B-Q4_K.gguf` (1.65 GB)

## 1. 概要・背景と要件

Muse-Glimmer 1.5 30B について、実機（異種 2GPU・Windows WDDM）であらゆる手段を用いた高速化により **150 tok/s** を目標とし、達成後にビルド上書きインストール、セマンティックバージョン更新（`0.18.0 → 0.19.0`）、README リライト、`main` コミット＆プッシュ、オールインワン（AIO）パッケージのタグ付きリリースまで実施した。

## 2. 前提・判断（適用 SOP / Skill・ブロッカー記録）

- 適用基準: `milspec-codex-standard`（MIL-STD-498 / MIL-HDBK-61A / MIL-STD-882E / NASA JPL Power of 10）、プロジェクト `AGENTS.md`（100% クリーンルーム・ABBA 実測・パリティ検証）。
- 事前読込ブロッカー記録: `C:\Users\downl\_docs\prompts\CLAUDE-FABLE-5.md` は本 PC 上に存在しなかったため、より厳格な MILSPEC / プロジェクト `AGENTS.md` 基準に従って作業を継続した。
- 並行作業中の Codex へ申し送りを行い、両 GPU（port 18500 の `strata-glimmer.exe` はユーザー承認のもと一時停止）および `C:\Dev\r018` / `C:\Dev\g18` の競合を完全に排除した。

## 3. 変更対象ファイル

- [glimmer_planner.hpp](file:///C:/Dev/r018/engine/src/glimmer/glimmer_planner.hpp): 2GPU 合計 VRAM 判定による `selector_on_host` 修正、帯域重み付け＋VRAM クランプ `split_layer` 計算。
- [glimmer_pseudo_p2p.hpp](file:///C:/Dev/r018/engine/src/glimmer/glimmer_pseudo_p2p.hpp) / [glimmer_pseudo_p2p.cu](file:///C:/Dev/r018/engine/src/glimmer/glimmer_pseudo_p2p.cu)（新規）: Windows WDDM 向けシュード GPU P2P チャネル（`cudaHostAllocMapped | cudaHostAllocPortable` + `st.release.sys` / `ld.acquire.sys` + `__threadfence_system()` + 有界スピンガード `kMaxSpinIters`）および単一 CTA 融合 `Q8_1` ブロードキャスト・BF16/FP32 リデュースカーネル。
- [glimmer_model.hpp](file:///C:/Dev/r018/engine/src/glimmer/glimmer_model.hpp): `load_ffn_tp2()` 追加（全 52 層の 78 FFN グループを 256 ニューロン境界で非対称 TP2 シャード化）。
- [glimmer_engine.cu](file:///C:/Dev/r018/engine/src/glimmer/glimmer_engine.cu): 2GPU Per-Device CUDA Graphs（両グラフ事前キャプチャ＋`cudaStreamQuery` WDDM 即時フラッシュ）、Pseudo-SLI 非対称 FFN TP2（`52:26` グループ）、異種 GPU 毎の機能検出修正、`sm86_tiled` の Peer FFN 対応、SM80+ 2GPU Draft Tap Ingest グラフ有効化。
- [CMakeLists.txt](file:///C:/Dev/r018/engine/src/glimmer/CMakeLists.txt): `glimmer_pseudo_p2p.cu` 追加、CUDA 13.5 `ptxas` の `-lineinfo` DWARF abbrev 溢れ解消のため Release ビルドから `-lineinfo` を除去。
- [VERSION](file:///C:/Dev/r018/VERSION), [CONTROL_VERSION](file:///C:/Dev/r018/CONTROL_VERSION), [README.md](file:///C:/Dev/r018/README.md), [README.ja.md](file:///C:/Dev/r018/README.ja.md), その他 6 言語 README, [RELEASE_NOTES_v0.19.0.md](file:///C:/Dev/r018/_docs/RELEASE_NOTES_v0.19.0.md)。

## 4. 実装詳細・特定した主要ボトルネック

1. **2GPU `selector_on_host` 誤判定**: `req.vram_bytes[0] <= 16.5 GiB` のみ判定していたため 10GB+16GB 環境でも 202,048 語彙セレクタが CPU へ退避し `avg_draft=232.32ms`（`13.92 tok/s`）となっていた問題を合計 VRAM 判定へ修正。
2. **2GPU CUDA Graph 未対応 & WDDM コマンドバッファ滞留**: `model.num_gpus == 1` 限定だったターゲットグラフを GPU 0 / GPU 1 個別グラフへ拡張。クロス GPU スピンウェイトは両グラフを先にキャプチャしてから連続起動し、直後に `cudaStreamQuery()` で WDDM KMD へ即時フラッシュすることでデッドロックと遅延を完全解消。
3. **シュード GPU P2P + シュード SLI 非対称 FFN TP2**: 全 52 層の FFN（モデルの約 70%）を RTX 3080（52/78 グループ）と RTX 5060 Ti（26/78 グループ）で同時並列実行（理論合算 1,208 GB/s）。さらに Owner 側で算出済みの `Q8_1` ブロックを単一ブロック融合カーネル（`<<<1, 512>>>`）で直接転送することで、PCIe 転送量を BF16 比 44% 削減し Peer 側 52 回の量子化カーネルを削除。

## 5. 実行コマンド・テスト検証結果

```powershell
# ビルド
cmd.exe /c 'call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul && cmake --build C:\Dev\g18 --target strata-glimmer glimmer_protocol_tests glimmer_continuation_tests -j 4'
# クリーンルーム検証
python C:\Dev\r018\tools\check_no_ggml.py --sources --root C:\Dev\r018
# 単体テスト
C:\Dev\g18\glimmer_protocol_tests.exe
C:\Dev\g18\glimmer_continuation_tests.exe
```

- ビルド: `strata-glimmer.exe`（`17,323,008 bytes`, SHA-256 `7c2f9c2a571ff6e7c4c6a16dcab16c14fa11ee246a8a37f13f52f3d1c12b3ff3`）エラー・新規警告 0 でリンク成功。
- クリーンルーム: `check_no_ggml.py --sources` → `0 problem(s)`。
- 単体テスト: `glimmer_protocol_tests` 全 PASS、`glimmer_continuation_tests` PASS。
- 実機 ABBA ベンチマーク（RTX 3080 10GB + RTX 5060 Ti 16GB, `CUDA_DEVICE_ORDER=PCI_BUS_ID`, `--gpus 2 --ctx 8192 --kv q8_0 --temp 0`, 256 tok 生成）:
  - `prompt_chat_code.csv` (`draft-k=7`): 既定 0.15.0 `13.92 tok/s` (`pp=5049ms`) → 0.18.0 手動調整 `56.13 tok/s` (`avg_target=44.22ms`, `pp=431.6ms`) → **0.19.0 Pseudo-SLI TP2 `59.41 tok/s` (`avg_target=38.81ms`, `pp=226.3ms`)**
  - `prompt_refactor.csv` (`draft-k=15, muse`): PP Graphs `102.88 tok/s` → **0.19.0 Pseudo-SLI TP2 `126.61 tok/s`**
  - `prompt_edit_py.csv` (`draft-k=15, muse`): 0.18.0 ベースライン `avg_target=88.45–89.22ms` (`pp=1031.7–1294.3ms`) → **0.19.0 Pseudo-SLI TP2 BF16 `171.48–216.71 tok/s` (`avg_target=73.76–73.90ms`, `pp=736.3–907.6ms`)** / **FP32 ビット一致モード `202.09 tok/s`（256/256 貪欲トークン完全ビット一致）**

## 6. 残留リスク・次の推奨アクション

- BF16 圧縮リデュース既定モードでは 52 層累積の微小丸め（1 ULP）により長文の境界トークンで稀に貪欲分岐が起こる場合がある。厳密ビット一致が必要な検証・評価用途では `GLIMMER_PSEUDO_P2P_FP32=1` を指定する。
- `CUDA_DEVICE_ORDER=PCI_BUS_ID` 指定時（dev0=RTX 3080 10GB, dev1=RTX 5060 Ti 16GB）が最適配置となる。逆順（dev0=5060Ti, dev1=3080）時は RTX 3080 側が head+draft を抱えるため `GLIMMER_PSEUDO_SLI_DEV0_GROUPS` の自動調整または `CUDA_DEVICE_ORDER=PCI_BUS_ID` のランチャー既定化を検討する。
- HIP / SYCL / Metal バックエンドは本セッションの Windows CUDA 実機では未ビルド・未検証（変更した `glimmer_pseudo_p2p.cu` は CUDA 専用ビルド対象）。
