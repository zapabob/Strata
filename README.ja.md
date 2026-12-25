# Hakua / Strata（はくあ）

[English](README.md) · [Deutsch](README.de.md) · [Español](README.es.md) · [Français](README.fr.md) · [Polski](README.pl.md) · [Português (Brasil)](README.pt-BR.md) · [简体中文](README.zh-CN.md)

手元の PC でローカル AI モデルを動かすデスクトップアプリです。**Chat** で対話し、**Models** でモデルを導入・管理しながら、**Monitor** でメモリ使用量や生成速度を確認できます。**Serving** の OpenAI・Anthropic 互換 API を使えば、同じ PC 上の外部アプリや開発ツールからも接続できます。

[ダウンロード](https://github.com/zapabob/Strata/releases) · [v0.15.0 リリースノート](_docs/RELEASE_NOTES_v0.15.0.md) · [対応ハードウェア](docs/AI_REFERENCE.md) · [トラブル対処](docs/TROUBLESHOOTING.md)

## v0.15.0 の主な変更点

- **クリーンルーム・オラクル参照実装 (`tools/oracle/`)**: 上流カタログおよび独自カタログ（GSO/RSQ、DFlash2、MTP、QSA、DSA、Loop/Layer-Repeat、FlashAttention-4、CHiPS、Q4-Lite、GLM-5.4、Muse-Glimmer、Inkling 2、NemoChonk 等）に対応する参照実装を **Python**・**C11**・**C++20**・**CUDA 13.5 + Tensor Core**（`sm_86` / `sm_120` 実機検証済）で整備しました。同一トークナイザーであれば混合量子化・量子化サイズ違いのモデル間比較検証にも対応しています。
- **DSV4.1 BF16 / Q8_0 Engram ブリッジ（GUI・CLI 対応）**: 既存の `tools/ds4_to_qwen4_engram/` 変換回路を **Muse-Glimmer 1.5 30B**・**GLM-5.4**・**Qwen4**（`q4_lite`）へ結線し、GUI 詳細設定および CLI（`--engram-bridge bf16|q8`、`--engram-corr`、`--dsv41-shard3`）から利用可能にしました。
- **Grammar MoE ルーティング（GUI・CLI 対応）**: GBNF グラマーの MoE 切り替え（`--grammar-moe`、`--grammar-moe-experts`、組み込み `json` / `code` / `math` / `tool` およびカスタム `name=path.gbnf`）を GUI・CLI の双方に反映しました。
- **クリーンルーム O(1) Fast-Weight KV-Cache & Fail-Closed SPILL（全 15 エンジン対応・MIT 独自実装）**: Trust-Region Delta-Rule 更新・Habituation 減衰・Salience アンカー保持・`O(ΔL)` 差分プリフィル・容量超過時の Fail-Closed `SPILL`（通常 `O(L)` KV への自動フォールバック）を備えた `FastWeightKvLayer`（C++20 + CUDA 13.5 カーネル）を全エンジン共通の `strata_core` / `strata_kernels` および GUI・CLI（`--fast-weight-kv`、`--fast-weight-kv-mib`、`--fast-weight-anchors`、`--fast-weight-kv-selftest`）へ統合しました。
- **UI・フィード・インストーラー・エンジンビルドの不具合修正**:
  - 日本語 UI で `"15.7 GB の の RAM + VRAM"` と助詞が重複する問題、および全 10 ロケールで `"Downloading the model 個のファイル"` のように文字列が混ざる問題を修正しました。
  - `strata_control.feed` がフォーク側リリースで HTTP 404 を受けた際、署名済み上流フィードへ自動フォールバックするよう修正しました（Ed25519 署名検証は厳格に維持）。
  - 新規環境で NSIS サイレントインストール（`/S`）が終了コード 2 で失敗する問題を修正しました。
  - `tools/build_hakua_engine.mjs` の Windows Defender 初回スキャンタイムアウトおよび MSVC `/LINKREPRO` 重複ライブラリ問題を修正し、非英語ロケール環境での `camera-capture.mjs` タイムアウトも解消しました。

## Windows x64 版の選び方

v0.15.0 は未署名のデスクトップリリースです。更新前にチャット履歴と設定をバックアップしてください。先に[対応ハードウェア](docs/AI_REFERENCE.md)と[モデルの容量](docs/MODELS.md)を確認してください。オールインワン版には全 15 ファミリ対応の統合 CUDA 13.5 エンジン 2 系統（`flash_next`・`q4_lite`、`sm_86` / `sm_120` 向け）と CUDA 13.5 ランタイム DLL を同梱しています。GPU ドライバーとモデルの重みは別途用意します。

| 配布ファイル | 起動方法 |
| --- | --- |
| `Strata-All-in-One-v0.15.0-windows-x64-cuda135.zip` | 短いパスにすべて展開し、起動中の Strata を閉じて `Start-Strata.cmd` を実行します。 |
| `Strata-0.15.0-windows-x64-setup.exe` | 現在の Windows ユーザー向けにインストールし、**Strata** を起動します。 |
| `Strata-0.15.0-windows-x64-portable.zip` | 新しいローカルフォルダーに展開し、`Strata\strata-desktop.exe` を開きます。 |

ファイルを開く前に、同じリリースから `SHA256SUMS` をダウンロードしてください。保存先で PowerShell を開き、以下のコマンドで表示される **Hash** の全桁を `SHA256SUMS` と照合します。

```powershell
Get-FileHash .\Strata-All-in-One-v0.15.0-windows-x64-cuda135.zip -Algorithm SHA256
Get-FileHash .\Strata-0.15.0-windows-x64-setup.exe -Algorithm SHA256
Get-FileHash .\Strata-0.15.0-windows-x64-portable.zip -Algorithm SHA256
```

## はじめかた

1. **Settings → Update engine** で GPU に合うエンジンを導入し、**Models** で対応モデルを選びます。詳細設定や **DSV4.1 Engram ブリッジ**・**Grammar MoE**・[複数 GPU への分散](docs/MULTI_GPU.md)は **Settings** から調整できます。
2. **Chat** で質問を送ります。画像について尋ねる場合は視覚対応モデルを選び、**＋ → Take a photo** を開きます。プレビュー表示後に **Capture** を押すと JPEG が添付されます（カメラが起動しないときは **Flip camera** を試してください）。
3. **Monitor** で VRAM/RAM 使用量とリクエスト履歴を確認します。外部アプリから使う場合は **Serving** でエンドポイントをコピーします。この PC 内だけで使う場合は `127.0.0.1` のままにしてください。

## Ubuntu 24.04 x86_64 版

Ubuntu 版パッケージは v0.15.0 リリースには含まれていません。Ubuntu 24.04 上で `tools/release/build_ubuntu.py` を使ってビルドします。Ubuntu 用オールインワン版にはブラウザー GUI、Node、Control、CUDA 13.5 の両エンジン（`flash_next`・`q4_lite`）が含まれます。

```sh
archive=Strata-All-in-One-v0.15.0-ubuntu-x86_64-cuda135.tar.gz
grep -F "  $archive" SHA256SUMS | sha256sum --check --strict - &&
mkdir strata-0.15.0 &&
tar -xzf "$archive" -C strata-0.15.0 &&
./strata-0.15.0/start-strata.sh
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
