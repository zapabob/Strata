# Hakua / Strata（はくあ）

[English](README.md) · [Deutsch](README.de.md) · [Español](README.es.md) · [Français](README.fr.md) · [Polski](README.pl.md) · [Português do Brasil](README.pt-BR.md) · [简体中文](README.zh-CN.md)

手元のPCで言語モデルを動かし、デスクトップアプリ、CLI、ローカルHTTP APIから利用できます。**Chat** で対話し、**Monitor** でメモリ使用量、入力処理速度、生成速度を確認できます。

**Windows x64 · v0.21.0**　[エンジン込みの一括導入](https://github.com/zapabob/Strata/releases/download/v0.21.0/Strata-All-in-One-v0.21.0-windows-x64-cuda135.zip) · [アプリの上書き更新](https://github.com/zapabob/Strata/releases/download/v0.21.0/Strata-0.21.0-windows-x64-setup.exe) · [リリースノート](https://github.com/zapabob/Strata/releases/tag/v0.21.0)

初めて使う方やエンジンも更新する方は、FlashとQ4 Liteを同梱したAll-in-One ZIPを選んでください。セットアップEXEはGUIとCLIを更新します。どちらも未署名です。[導入手順とSHA-256の確認](#windows-x64で使い始める) · [対応機器とモデル](docs/AI_REFERENCE.md) · [トラブル対処](docs/TROUBLESHOOTING.md)

## 0.21.0の変更点

[公式 0.2.48](https://github.com/Niko1221/Strata/releases/tag/v0.2.48)のモデル管理・推論サーバーの更新を取り込み、Muse TP2、FlashとQ4 Liteの起動経路、ローカル記憶機能を維持しました。

WindowsのAll-in-Oneには、FlashとQ4 Liteの両方にCUDA画像リーダー（SM 86・SM 120対応）を同梱しています。対応するQwenモデルでは、そのモデル用の画像投影ファイル（mmproj）を指定してください。MuseはGlimmer専用の画像処理を使います。モデル本体とmmprojは別途必要です。

- **Hakuaチャット**で読み取りを許可すると、そのターンに限り管理中のSOUL.mdとMEMORY.mdを参照します。要約の保存は別に選べます。
- **設定 → チャット → チャットコンテキスト → 古いメッセージを要約**から自動要約の開始条件と20%目標を設定できます。
- **クラウド接続**のAPIキーはWindowsのユーザー環境変数に保存します。暗号化はされません。移行時に読み戻しを確認してからJSONのキーを変数名に置き換えます。保存先を別フォルダーに移した場合は再入力してください。

**0.20.1からの更新**　旧パッチの再適用は不要です。TP2 Patch 2を適用済みの場合は、更新前にStrataを終了し、`Strata-TP2.cmd` の **R** で元の起動設定に戻してください。

- **起動設定**　モデルごとのコンテキスト上限やGPUの役割指定を維持し、起動プランの作成中にカタログの参照結果を再利用します。
- **Muse**　画像を添える場合は画像対応の実行経路を選びます。Juliettaなどの研究用引数と画像用引数を同時に指定した場合は、起動時に理由を表示して停止します。
- **Windows**　GUIとCLIは同じエンジンを使います。初めて導入する場合は、FlashとQ4 Liteの両方を含むAll-in-One ZIPを選んでください。

### Museの実機測定

RTX 5060 TiとRTX 3080で、Muse-Glimmer 1.5 30Bの2モデルをTP2、Q4_KのDFlashドラフト、32Kコンテキストで検証しました。公式コミュニティベンチマークを各1周実行し、どちらも失敗・スキップは0件でした。短文3問のデコード中央値と16,212トークンの入力処理速度は、CHiPS UD-IQ4_XSでそれぞれ35.9、399.9トークン/秒、Cyber Q4_K_Mで36.2、400.7トークン/秒でした。回答精度はこの試験の対象外です。

DFlashは短文3問で候補1,339トークンのうち207トークンを採用しました。公式のコミュニティベンチマークを1回実行した結果です。

## Windows x64で使い始める

配布一覧に **v0.21.0** があることを確認してから、用途に合うファイルを1つ選びます。Windows版は未署名です。NVIDIAドライバーとモデルの重みは別途用意してください。

| ファイル | 用途と手順 |
| --- | --- |
| [`Strata-All-in-One-v0.21.0-windows-x64-cuda135.zip`](https://github.com/zapabob/Strata/releases/download/v0.21.0/Strata-All-in-One-v0.21.0-windows-x64-cuda135.zip) | **アプリとCUDA 13.5エンジンをまとめて導入**。Strataを閉じ、短いパスの空フォルダーにすべて展開して `Start-Strata.cmd` を実行します。初回はユーザーごとのフォルダーに配置します。 |
| [`Strata-0.21.0-windows-x64-setup.exe`](https://github.com/zapabob/Strata/releases/download/v0.21.0/Strata-0.21.0-windows-x64-setup.exe) | **既存アプリの更新**。会話と設定をバックアップしてStrataを閉じ、従来と同じインストール先を指定します。エンジンは別に導入します。 |
| [`Strata-0.21.0-windows-x64-portable.zip`](https://github.com/zapabob/Strata/releases/download/v0.21.0/Strata-0.21.0-windows-x64-portable.zip) | **ポータブル版**。新しいフォルダーに全体を展開し、`strata-desktop.exe` を起動します。エンジンは別に導入します。 |

ファイルを開く前に、同じリリースの [`SHA256SUMS`](https://github.com/zapabob/Strata/releases/download/v0.21.0/SHA256SUMS) にある同名ファイルの値と、SHA-256の全桁を照合します。All-in-One ZIPなら、ダウンロード先で次のPowerShellコマンドを実行します。

```powershell
Get-FileHash .\Strata-All-in-One-v0.21.0-windows-x64-cuda135.zip -Algorithm SHA256
```

## 最初の会話

1. **Models** で対応モデルを選ぶか、手元のGGUFを読み込みます。GPUごとの空きVRAMとメインメモリの空きを確認します。
2. **Chat** で短い質問を送ります。画像を使う場合は **Settings** で画像対応モデルとそのモデル用のプロジェクターを選び、画像を添付します。
3. ほかのアプリから使うときは **Serving** で接続先とモデルIDをコピーします。このPCだけで使う場合は `127.0.0.1` のままにします。

## 0.20.1の混合量子化GGUF対応

CMakeでビルドしたUniversalの復号器は、**37種類のテンソル格納形式**を読めます。ファイル名が `Q4_K_M` でも、一部のテンソルには `Q6_K` が使われることがあります。分割ファイルごとに各テンソルの型、形状、データ範囲を確認します。

独立したFP64復号器で格納済みの重みを抜き取り検証します。量子化前の重みとの差は測れません。モデルを動かすには構造や演算にも対応したエンジンが必要です。活性の回転を伴うGyroやPrismには、該当する変換を扱える専用エンジンを使います。

[Strata 0.2.45](https://github.com/Niko1221/Strata/releases/tag/v0.2.45) の更新を取り込み、ベンチマーク結果をPNG画像に書き出せるようになりました。統合エンジンでMuse-Glimmerを層単位で分割するときは `--tp 0` を指定します。HakuaのC11・C++20・CUDA 13.5実装を[公式StrataとFP64参照で照合](engine/tests/muse_glimmer/strata_oracle/README.md)しました。FP64とは37形式、公式CPU実装とは対応する26形式を比較しています。

[形式別の仕様と制約](engine/src/universal_gguf/ORACLE_LAYERS.md) · [FP64検証手順](engine/tests/muse_glimmer/FP64_AUDIT.md)

## ターミナルから使う

`strata` にパスが通っていれば、1行目でEngramを無効にしたMuse-Glimmerの起動計画を確認できます。推論は始まりません。2行目はサーバーの稼働状況を表示します。

```sh
strata launch --plan --family glimmer --parallel 1 --engram-dtype off
strata launch --status
```

### Muse-GlimmerとQ4D4

**設定 → DSV4.1 Engram の取得先** は通常オフで使えます。手元の表を読む場合はローカルのQ8_0を選びます。**Hugging Face Q8_0（必要な行のみ）** を選ぶと、固定リビジョンからHTTPSで必要な行を取得します。取得先には入力に応じて変わる行の位置が伝わります。

同時実行数を1に設定し、Muse用の対応するmHCアダプターを指定します。語彙の結合順位を含むQ4D4変換表がアダプターに埋め込まれていない場合は、その表も指定します。以下はオンライン取得の起動計画を確認する例です。ファイル名は実際のパスに置き換えてください。

```sh
strata launch --plan --family glimmer --parallel 1 --engram-dtype hf-q8 --engram-corr "muse-adapter.gguf" --q4d4-map "muse.q4d4"
```

モデルやエンジンのダウンロード予定を確認し、起動するときだけ `--plan` を外します。Engramを無効に戻すには、上の最初の例のようにファイル指定を外し、`--engram-dtype off` で起動します。

### 実験機能

- **Muse 常駐KV（BasinKV）** は既定でオフです。`--resident-kv all` は候補の全ページを採点し、`--resident-kv rotate256` は各ステップでヘッドごとに最大256ページを巡回します。どちらもスパース注意を使うため回答が変わることがあります。INT8の履歴を置くメインメモリは文脈長に応じて増えます。同時実行数は1、KVは自動またはFP16を選び、投機、先読み、QSA索引はオフにします。比較用の通常動作には `--resident-kv off` で戻せます。
- **光円錐による選択**は対応するQSA層で、**二重確率行列による残差の混合**は対応する4ストリーム層で既定オンです。比較するときは起動コマンドに `--hp-lightcone off --hp-residual off` を追加して両方とも無効にできます。

### QSA indexer

任意の補助索引には、[`MGQSA001`](docs/MUSE_MOE4.md#qsa-indexer) と `SFQSA002` の2形式があります。ネイティブエンジン `strata-glimmer` に `--qsa-index FILE` で指定します。`SFQSA002` は同時実行数1、投機と先読みをオフにして使います。同じ入力で `--qsa-index off` の結果と比較してください。

## 開発と検証

リポジトリ直下で `python tools/check` を実行します。`app/host` の検査は `npm ci`、`npm run typecheck`、`npm test`、`npm run build` の順です。ブラウザーでの動作とGPUでの実推論は個別に確認します。

[Terminal](docs/TERMINAL_LAUNCH.md) · [ソースからの導入](docs/SOURCE_INSTALL.md) · [複数GPUの設定](docs/MULTI_GPU.md) · [上流のStrata](https://github.com/Niko1221/Strata) · [MITライセンス](LICENSE)

モデルの重みと同梱ライブラリにはそれぞれのライセンスが適用されます。

## [Windows v0.20.0 モデル管理画面の修正パッチ 1（ZIP）](https://raw.githubusercontent.com/zapabob/Strata/refs/tags/catalog-patch-1-0.20.0/tools/release/catalog-patch/Strata-v0.20.0-Catalog-Patch-1-windows-x64.zip)

**0.20.0専用です。** 0.20.1には修正が含まれるため、このパッチを適用しないでください。

カタログの一部が欠けているとモデル管理画面が開かない問題を修正します。Strata を終了し、ZIP 内の `Strata-Catalog.cmd` と `catalog-patch.cjs` を `strata-desktop.exe` と同じフォルダーに展開してください。`Strata-Catalog.cmd` を開き、**A** で適用、**C** で状態確認、**R** で復元できます。**PATCHED** と表示されたら Strata を起動してください。未署名の差分パッチで、元の v0.20.0 配布物には含まれません。

ZIP の SHA-256 は `23fcd113c7ee26e9f55b91a1e189c128d1e6dc6c46bb8a4aae7bee6cf1b49c53` です。
