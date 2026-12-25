# Hakua / Strata（はくあ）

[English](README.md) · [Deutsch](README.de.md) · [Español](README.es.md) · [Français](README.fr.md) · [Polski](README.pl.md) · [Português (Brasil)](README.pt-BR.md) · [简体中文](README.zh-CN.md)

手元の PC でローカル AI モデルを動かすデスクトップアプリです。**Chat** で対話し、**Models** でモデルを導入・管理しながら、**Monitor** でメモリ使用量や生成速度を確認できます。**Serving** の OpenAI・Anthropic 互換 API を使えば、同じ PC 上の外部アプリや開発ツールからも接続できます。

[ダウンロード](https://github.com/zapabob/Strata/releases) · [v0.14.2 リリースノート](_docs/RELEASE_NOTES_v0.14.2.md) · [対応ハードウェア](docs/AI_REFERENCE.md) · [トラブル対処](docs/TROUBLESHOOTING.md)

## v0.14.2 の主な変更点

- **上流 v0.2.42 統合**: **NemoChonk-Nano-95B-A7B**（公式 ISTA-DASLab GSQ-RCO 5種と `IQ1_S`）、**DeepSeek-V4.1-Flash-1214**（2系統ランナー維持・非対称マルチ GPU の `--gpu-mode peer`・CUDA デコードグラフ）、**Qwen4-35B-A3B**、**Qwen3.8-Flash-Next**、**Hy4-Flash**、**Muse-Glimmer 1.5 30B**、**Ling-3.2-Air**、**Inkling 2 Mini** のカタログとエンジン改善を取り込みました。
- **Hakua Desktop Hub とマルチ GPU 連携**: デスクトップからの Hub ダウンロード、統合 CUDA ターゲット、マルチ GPU 識別・並列サービングの整合性向上、オプションの Julietta ドラフト対応を統合しました。
- **Chat からのカメラ撮影**: **＋ → Take a photo** で最初の映像フレームを待ってから **Capture** を有効化し、起動失敗時は **Flip camera** で再試行して JPEG 添付できます。
- **API コンテキスト長への対応拡大**: OpenAI・Claude への直接接続でモデルごとのコンテキスト長を履歴・メーター・エージェントルーティングに反映し、収まる範囲で 40 件を超えるメッセージも保持できます。
- **Windows の安定性改善**: サンプリングシードの初期化、エンジン終了時の診断情報、スロットログ収集を改善しました。

## Windows x64 版の選び方

v0.14.2 は未署名のデスクトップリリースです。更新前にチャット履歴と設定をバックアップしてください。先に[対応ハードウェア](docs/AI_REFERENCE.md)と[モデルの容量](docs/MODELS.md)を確認してください。オールインワン版には全 15 ファミリ対応の統合 CUDA 13.5 エンジン 2 系統（`flash_next`・`q4_lite`、`sm_86` / `sm_120` 向け）と CUDA 13.5 ランタイム DLL を同梱しています。GPU ドライバーとモデルの重みは別途用意します。

| 配布ファイル | 起動方法 |
| --- | --- |
| `Strata-All-in-One-v0.14.2-windows-x64-cuda135.zip` | 短いパスにすべて展開し、起動中の Strata を閉じて `Start-Strata.cmd` を実行します。 |
| `Strata-0.14.2-windows-x64-setup.exe` | 現在の Windows ユーザー向けにインストールし、**Strata** を起動します。 |
| `Strata-0.14.2-windows-x64-portable.zip` | 新しいローカルフォルダーに展開し、`Strata\strata-desktop.exe` を開きます。 |

ファイルを開く前に、同じリリースから `SHA256SUMS` をダウンロードしてください。保存先で PowerShell を開き、以下のコマンドで表示される **Hash** の全桁を `SHA256SUMS` と照合します。

```powershell
Get-FileHash .\Strata-All-in-One-v0.14.2-windows-x64-cuda135.zip -Algorithm SHA256
Get-FileHash .\Strata-0.14.2-windows-x64-setup.exe -Algorithm SHA256
Get-FileHash .\Strata-0.14.2-windows-x64-portable.zip -Algorithm SHA256
```

## はじめかた

1. **Settings → Update engine** で GPU に合うエンジンを導入し、**Models** で対応モデルを選びます。詳細設定や[複数 GPU への分散](docs/MULTI_GPU.md)は **Settings** から調整できます。
2. **Chat** で質問を送ります。画像について尋ねる場合は視覚対応モデルを選び、**＋ → Take a photo** を開きます。プレビュー表示後に **Capture** を押すと JPEG が添付されます（カメラが起動しないときは **Flip camera** を試してください）。
3. **Monitor** で VRAM/RAM 使用量とリクエスト履歴を確認します。外部アプリから使う場合は **Serving** でエンドポイントをコピーします。この PC 内だけで使う場合は `127.0.0.1` のままにしてください。

## Ubuntu 24.04 x86_64 版

Ubuntu 版パッケージは v0.14.2 リリースには含まれていません。Ubuntu 24.04 上で `tools/release/build_ubuntu.py` を使ってビルドします。Ubuntu 用オールインワン版にはブラウザー GUI、Node、Control、CUDA 13.5 の両エンジン（`flash_next`・`q4_lite`）が含まれます。

```sh
archive=Strata-All-in-One-v0.14.2-ubuntu-x86_64-cuda135.tar.gz
grep -F "  $archive" SHA256SUMS | sha256sum --check --strict - &&
mkdir strata-0.14.2 &&
tar -xzf "$archive" -C strata-0.14.2 &&
./strata-0.14.2/start-strata.sh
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

Playwright で **Chat**・**Models**・**Settings**・**Monitor**・**Serving** の各画面と、Hakua チャット・仮想映像によるカメラ撮影を検証します。GPU での実推論は別途検証してください（[GLM-5.4 の実験用 CUDA テスト](engine/tests/glm54/README.md)参照）。

[CLI](docs/TERMINAL_LAUNCH.md) · [ソースからの導入](docs/SOURCE_INSTALL.md) · [上流 Strata](https://github.com/Niko1221/Strata) · [MIT ライセンス](LICENSE)

各モデルには個別のライセンスが適用されます。
