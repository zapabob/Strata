# Hakua / Strata（はくあ）

[English](README.md) · [Deutsch](README.de.md) · [Español](README.es.md) · [Français](README.fr.md) · [Polski](README.pl.md) · [Português do Brasil](README.pt-BR.md) · [简体中文](README.zh-CN.md)

手元のPCで言語モデルを動かし、画像を添えて質問したり、同じモデルをほかのアプリから使ったりできます。デスクトップとターミナルでモデル設定を共有し、**Monitor** でメモリ使用量、入力の処理速度、生成速度を確認できます。

[v0.19.0 をダウンロード](https://github.com/zapabob/Strata/releases/tag/v0.19.0) · [リリースノート](_docs/RELEASE_NOTES_v0.19.0.md) · [対応機器とモデル](docs/AI_REFERENCE.md) · [トラブル対処](docs/TROUBLESHOOTING.md)

## Windowsで使い始める

用途に合わせて1つ選びます。Windows x64版は未署名です。モデルの重みは別途用意してください。

| 用途 | ダウンロード | 使い方 |
| --- | --- | --- |
| CUDA 13.5エンジンも一緒に導入する | [All-in-One ZIP](https://github.com/zapabob/Strata/releases/download/v0.19.0/Strata-All-in-One-v0.19.0-windows-x64-cuda135.zip) | 短いパスの空フォルダーに展開し、Strataを閉じて `Start-Strata.cmd` を実行します。 |
| すでに使っているアプリを更新する | [インストーラー](https://github.com/zapabob/Strata/releases/download/v0.19.0/Strata-0.19.0-windows-x64-setup.exe) | 会話と設定をバックアップし、Strataを閉じて従来と同じ場所に上書きします。 |
| フォルダー単位でアプリを管理する | [ポータブルZIP](https://github.com/zapabob/Strata/releases/download/v0.19.0/Strata-0.19.0-windows-x64-portable.zip) | 全体を展開し、`strata-desktop.exe` を起動します。 |

実行前に [SHA256SUMS](https://github.com/zapabob/Strata/releases/download/v0.19.0/SHA256SUMS) と照合してください。All-in-One ZIP の場合は PowerShell から次を実行します。

```powershell
Get-FileHash .\Strata-All-in-One-v0.19.0-windows-x64-cuda135.zip -Algorithm SHA256
```

1. **Models** でVRAMとメインメモリに収まるモデルを選ぶか、手元の対応GGUFを読み込みます。インストーラー版とポータブル版ではエンジンを別に管理します。
2. **Chat** で短い質問を送ります。画像を使うときは、そのモデル用の画像プロジェクターを選び、画像を添付してください。画像ボタンが見えない場合は **Settings** でモデルとエンジンの組み合わせを確認します。
3. 別のアプリで使うときは **Serving** から接続先とモデルIDをコピーします。このPCだけで使う場合、待ち受けアドレスは `127.0.0.1` のままにします。

## 0.19.0で変わったこと

**Muse-Glimmer Windows WDDM 向けシュード GPU P2P & シュード SLI 非対称 FFN TP2**　ネイティブ `cudaDeviceEnablePeerAccess` が使えない Windows WDDM の異種 2GPU 環境（例：RTX 3080 10 GB `sm_86` 760 GB/s ＋ RTX 5060 Ti 16 GB `sm_120` 448 GB/s）において、`strata-glimmer` が以下を統合しました：

- **シュード GPU P2P (`glimmer_pseudo_p2p.cu`)**: `cudaHostAllocMapped | cudaHostAllocPortable` ゼロコピー共有メモリとシステムスコープの acquire/release アトミック（`st.release.sys` / `ld.acquire.sys` + `__threadfence_system()`）、および WDDM キュー即時フラッシュ（`cudaStreamQuery`）を各 GPU の CUDA Graph（`graph_dev0` + `graph_dev1`）内部へ直接組み込みました。
- **シュード SLI 非対称 FFN TP2**: 全 52 層の 78 FFN スーパーブロックを両 GPU の実効帯域比で分割（例：RTX 3080 52 グループ : RTX 5060 Ti 26 グループ＝合計 1,208 GB/s 同時稼働）し、事前量子化済み `Q8_1` 活性を単一ブロック融合カーネルで直接転送します（BF16 比 PCIe 転送量 44% 削減・Peer 側量子化ゼロ）。
- **2GPU プランナー・異種 GPU 機能検出修正**: 合計 VRAM が 16.5 GiB 超の 2GPU 環境では DFlash-2 セレクタを既定で GPU 配置（CPU 側 232ms/round 劣化を解消）し、実測帯域比分割および `sm_86` タイル化 + `sm_120` NVFP4/FP8 Prefill の同時有効化に対応しました。

実機計測（**RTX 3080 10 GB + RTX 5060 Ti 16 GB**, `Muse-Glimmer-1.5-30B-CHiPS-Abliterated-UD-IQ4_XS.gguf` + `dflash-Muse-Glimmer-1.5-30B-Q4_K.gguf`, Windows 11, CUDA 13.5, `--gpus 2 --ctx 8192 --kv q8_0 --temp 0`）：

| ワークロード（256 tok 生成） | 0.15.0 既定ベースライン | 0.18.0 調整ベースライン | **0.19.0 Pseudo-SLI TP2 + Pseudo-P2P** | 備考 |
| --- | --- | --- | --- | --- |
| 新規コード生成 (`draft-k=7`) | `13.92 tok/s` (`pp=5049ms`) | `56.13 tok/s` (`avg_target=44.2ms`) | **`59.41 tok/s`** (`avg_target=38.8ms`, `pp=226ms`) | 検証遅延 -17%、既定比 4.27× |
| クラスリファクタリング (`draft-k=15, muse`) | — | `102.88 tok/s` (PP Graphs) | **`126.61 tok/s`** (`pp=950ms`) | PP Graphs 比 +23% |
| コード編集・拡張 (`draft-k=15, muse`) | — | `avg_target=88.8ms` (`pp=1163ms`) | **`171.5–216.7 tok/s`** (BF16) / **`202.09 tok/s`** (FP32) | FP32 モードで 256/256 トークン完全ビット一致確認済み |

切替・調整用環境変数: `GLIMMER_PSEUDO_SLI=0`（TP2 無効化）、`GLIMMER_PSEUDO_P2P=0`（DMA フォールバック）、`GLIMMER_PSEUDO_P2P_FP32=1`（完全 FP32 一致リデュース）、`GLIMMER_PSEUDO_SLI_DEV0_GROUPS=N`（GPU 0 FFN グループ数手動指定）。

**0.18.0 からの継続機能**　Muse-Glimmer 先読み（`auto` / `muse`）、DeepSeek Engram（ローカル表 / `hf-q8`）、研究用 `--muse-log-pages` KV 履歴管理もそのまま利用できます。

## ターミナルから使う

[ターミナル版の設定](docs/TERMINAL_LAUNCH.md) が済んだら、まず起動計画を表示できます。`--plan` は推論を開始しません。

```sh
strata launch --plan --family glimmer --glimmer-lookahead auto
strata launch --status
```

## 開発と検証

[ソースからの導入](docs/SOURCE_INSTALL.md) · [複数GPUの設定](docs/MULTI_GPU.md) · [Windowsの配布手順](docs/HAKUA_RELEASE.md)

デスクトップの検査は `app/host` で `npm ci`、`npm run typecheck`、`npm test`、`npm run build` の順に実行します。リポジトリ直下の `python tools/check` は利用できる開発環境に応じて各検査を実行します。

[上流のStrata](https://github.com/Niko1221/Strata) · [MITライセンス](LICENSE) · モデルと同梱ライブラリにはそれぞれのライセンスが適用されます。
