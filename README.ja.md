# Hakua / Strata（はくあ）

[English](README.md) · [Deutsch](README.de.md) · [Español](README.es.md) · [Français](README.fr.md) · [Polski](README.pl.md) · [Português (Brasil)](README.pt-BR.md) · [简体中文](README.zh-CN.md)

手元の PC でローカル AI モデルを動かすデスクトップアプリです。**Chat** で対話し、**Models** でモデルを導入・管理しながら、**Monitor** でメモリ使用量や生成速度を確認できます。**Serving** の OpenAI・Anthropic 互換 API を使えば、同じ PC 上の外部アプリや開発ツールからも接続できます。

[ダウンロード](https://github.com/zapabob/Strata/releases) · [v0.17.0 リリースノート](_docs/RELEASE_NOTES_v0.17.0.md) · [対応ハードウェア](docs/AI_REFERENCE.md) · [トラブル対処](docs/TROUBLESHOOTING.md)

## v0.17.0 の主な変更点

- **4トークン単位双曲線位相整合補間＋HorizonKV `SBOX-8` スパース O(1) KV＋`SalienceNeedleVault`**: 4トークン単位読みに対して閉形式の双曲線補間（`Z_4` / `M_4`、従来重心の誤差 **2.17×10⁻²** に対し **4.41×10⁻¹⁰** と **約4,900万分の1** に低減）、中盤の数値・識別子を厳密保持する 4-way 連想 `SalienceNeedleVault`、およびクリーンルーム MIT 統合の HorizonKV 方式 `QBox × KBox`（`SBOX-8`）固定予算スパース選択＋Host-RAM INT8 コールドリング（`ri=16` 非同期更新・`</think>` Tombstone・RTX 3080 / RTX 5060 Ti 実機で 3 回連続 GPU Rebase 時も **VRAM 増加 0 B**）をエンジン・CUDA 13.5・FP64 Oracle に統合しました。

- **公式上流（`Niko1221/Strata` v0.2.44 / engine 0.1.96）との完全 3-way マージ**: 4 ベンダー対応 **Hy4.1-Flash GGUF**（CUDA / HIP / Metal / SYCL、DFly2.1 + Vision、30×512 SWA リング KV、4K–1M コンテキスト、`--parallel`）、**NemoChonk GSQ-RCO** CUDA Stage 1 & 2 最適化、TUI/CLI ダウンロード修正を取り込みつつ、Hakua 独自機能を完全維持して公式 API へ追従しました。
- **DSV4.1 Engram（N-gram）の GUI・CLI 一気通貫結線（GLM-5.4 / Meta Glimmer / Qwen4）**: `DeepSeek-V4.1-Flash-1214-engram-Q8_0.gguf_file` および BF16 Engram テーブルを **GLM-5.4**（`strata-glm54`）・**Meta Glimmer / Muse-Glimmer**（`strata-glimmer`）・**Qwen4** へ C++ エンジン・デスクトップ GUI（`NativeSettings`）・CLI（`--engram-dtype` / `--dsv41-shard3` / `--ngram-table` / `--engram-corr`）のすべてで結線しました。
- **O(1) 検索＋プレフィル読み出し隠蔽**: 4-way セットアソシアティブ厳密 O(1) 固定容量キャッシュ＋常駐ワーカースレッド＋非ブロッキング CUDA H2D ストリーム（`engine/include/strata/core/o1_prefill_engram.hpp`）を実装し、Layer 0 プレフィル GEMM の裏で Engram 読み出しレイテンシを **100.0% 隠蔽**（露出待ち **0 µs**・ウォーム O(1) ヒット **512/512**・ビット完全一致を RTX 3080 / RTX 5060 Ti 実機で確認）。
- **クリーンルーム MIT CUDA 13.5 / C++20 ツール群＆改定 Oracle GGUF（`tools/`）**: RTX 3080 (`sm_86`) ソフトウェア **MXFP4 / NVFP4** 推論層（Decode GEMV **201.5 / 279.1 GB/s**・Prefill **69.9 TFLOPS**）、1-SM **GPU Soft-MCU**（**6.92×〜8.09×** 高速化）、**厳密 Total-O(1) 階層 KV**、RTX 3080 FP16-accum **105.8 TFLOPS**＋L2 永続ウィンドウ（**1472.7 GB/s**）、および `MXFP4`/`NVFP4`/`Engram`/`O1-prefill` 対応の改定 **Oracle GGUF** を収録。
- **非対称マルチ GPU＆ダウンロード安定化**: 先頭 GPU プライマリ系エンジンの最大 VRAM 自動先頭配置、`drafting: off` 時の `--draft` 除去、Windows 並列ダウンロード時のスレッドロック保護を継続搭載。

## Windows x64 版の選び方

v0.17.0 は未署名のデスクトップリリースです。更新前にチャット履歴と設定をバックアップしてください。先に[対応ハードウェア](docs/AI_REFERENCE.md)と[モデルの容量](docs/MODELS.md)を確認してください。オールインワン版には全 15 ファミリ対応の統合 CUDA 13.5 エンジン 2 系統（`flash_next`・`q4_lite`、`sm_86` / `sm_120` 向け）と CUDA 13.5 ランタイム DLL を同梱しています。GPU ドライバーとモデルの重みは別途用意します。

| 配布ファイル | 起動方法 |
| --- | --- |
| `Strata-All-in-One-v0.17.0-windows-x64-cuda135.zip` | 短いパスにすべて展開し、起動中の Strata を閉じて `Start-Strata.cmd` を実行します。 |
| `Strata-0.17.0-windows-x64-setup.exe` | 現在の Windows ユーザー向けにインストールし、**Strata** を起動します。 |
| `Strata-0.17.0-windows-x64-portable.zip` | 新しいローカルフォルダーに展開し、`Strata\strata-desktop.exe` を開きます。 |

ファイルを開く前に、同じリリースから `SHA256SUMS` をダウンロードしてください。保存先で PowerShell を開き、以下のコマンドで表示される **Hash** の全桁を `SHA256SUMS` と照合します。

```powershell
Get-FileHash .\Strata-All-in-One-v0.17.0-windows-x64-cuda135.zip -Algorithm SHA256
Get-FileHash .\Strata-0.17.0-windows-x64-setup.exe -Algorithm SHA256
Get-FileHash .\Strata-0.17.0-windows-x64-portable.zip -Algorithm SHA256
```

## はじめかた

1. **Settings → Update engine** で GPU に合うエンジンを導入し、**Models** で対応モデルを選びます。詳細設定や **DSV4.1 Engram Q8_0 ブリッジ**・**Grammar MoE**・**O(1) Fast-Weight KV**・[複数 GPU への分散](docs/MULTI_GPU.md)は **Settings** から調整できます。
2. **Chat** で質問を送ります。画像について尋ねる場合は視覚対応モデルを選び、**＋ → Take a photo** を開きます。プレビュー表示後に **Capture** を押すと JPEG が添付されます（カメラが起動しないときは **Flip camera** を試してください）。
3. **Monitor** で VRAM/RAM 使用量とリクエスト履歴を確認します。外部アプリから使う場合は **Serving** でエンドポイントをコピーします。この PC 内だけで使う場合は `127.0.0.1` のままにしてください。

## Ubuntu 24.04 x86_64 版

Ubuntu 版パッケージは v0.17.0 リリースには含まれていません。Ubuntu 24.04 上で `tools/release/build_ubuntu.py` を使ってビルドします。Ubuntu 用オールインワン版にはブラウザー GUI、Node、Control、CUDA 13.5 の両エンジン（`flash_next`・`q4_lite`）が含まれます。

```sh
archive=Strata-All-in-One-v0.17.0-ubuntu-x86_64-cuda135.tar.gz
grep -F "  $archive" SHA256SUMS | sha256sum --check --strict - &&
mkdir strata-0.17.0 &&
tar -xzf "$archive" -C strata-0.17.0 &&
./strata-0.17.0/start-strata.sh
```

同じ PC のブラウザーで `http://127.0.0.1:8791` を開きます。使用中は端末を開いたままにし、終了時は `Ctrl+C` を押してください。

## GUI 回帰テストを実行する

Node と Edge または Chromium を用意し、`app/host` で PowerShell から実行します。

```powershell
npm ci
npm run typecheck
npm run build
node tests/browser/camera-capture.mjs
node tests/browser/hakua-nav-regression.mjs
npm run serve
```

ホストを起動したまま別の端末で `app/host` を開き、`node scripts/pw-real-e2e.mjs` を実行します（既定の `http://127.0.0.1:8791` 以外を使う場合は `STRATA_URL` を指定）。

Playwright で **Chat**・**Models**・**Settings**・**Monitor**・**Serving** の各画面と、Hakua チャット・仮想映像によるカメラ撮影を検証します。GPU での実推論は別途検証してください（[GLM-5.4 の実験用 CUDA テスト](engine/tests/glm54/README.md)・[クリーンルーム・オラクル参照実装](tools/oracle/README.md)参照）。

[CLI](docs/TERMINAL_LAUNCH.md) · [ソースからの導入](docs/SOURCE_INSTALL.md) · [上流 Strata](https://github.com/Niko1221/Strata) · [MIT ライセンス](LICENSE)

各モデルには個別のライセンスが適用されます。
