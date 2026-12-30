# Strata / Hakua v0.20.0 for Windows x64

## Pick a download

- **All-in-One ZIP** includes the desktop setup and two CUDA 13.5 engine components. Extract the whole archive into an empty folder and run `Start-Strata.cmd`.
- **Setup EXE** updates the desktop, bundled CLI and Control. **Portable ZIP** carries the same app files for a separate directory. These two downloads need a separate engine.
- **Muse-Glimmer** is included in both unified engines in the All-in-One ZIP. A compatible DFlash drafter is a separate model file.
- These Windows files are unsigned. Compare the SHA-256 of each downloaded file with its line in `SHA256SUMS` before use. Model weights, voice recordings, adapters and NVIDIA drivers are separate.

## Desktop, CLI and engine

This release integrates [Strata v0.2.46](https://github.com/Niko1221/Strata/releases/tag/v0.2.46). Export a benchmark as a standard or ranked PNG without sending the result to an image service. For the unsigned Windows package, update manually. Window controls remain available while the in-app updater is disabled.

The unified executable selects the image-capable Muse runner with `--family muse-glimmer --glimmer-image`. Keep the research runner’s GPU ordinal list, RAM budgets and Julietta options separate from image options such as `--parallel`. For example, `--gpus 2` in image mode is a device count. The research runner accepts a comma-separated list such as `--gpus 0,1`.

## Independent decoder comparison

Hakua’s C11, C++20 and CUDA 13.5 paths run independently of the pinned Strata CPU reference. Strata covered 2,141 of 2,285 windows in 26 formats. All 4,078,136 comparable coordinates matched on each GPU. The remaining 144 windows in 11 formats were checked against FP64. See the [reference build and coverage](https://github.com/zapabob/Strata/blob/v0.20.0/engine/tests/muse_glimmer/strata_oracle/README.md).

## Mixed GGUF

The Universal C11 and CUDA paths decode 37 tensor storage types. The loader checks per-tensor geometry, payload limits and split directories. It handles a metadata-only primary shard and checks the total tensor count across parts. PLE lookup now stops at the most recent EOS in its n-gram window.

We compared 4,373,048 sampled values per device against an independent C++20 FP64 decoder. The RTX 3080 and RTX 5060 Ti reproduced every sampled stored value. The maximum absolute error in the synthetic GPU dot products was 0.0001220703125, with no bound violations. The audit covered 763 of 40,325 tensors across 48 configurations, including supplemental formats and controls. This tests stored coordinates. It cannot establish end-to-end inference support for each architecture or recover the original quantization error.

[Reproduction instructions](https://github.com/zapabob/Strata/blob/v0.20.0/engine/tests/muse_glimmer/FP64_AUDIT.md) · [Per-type results](https://github.com/zapabob/Strata/blob/v0.20.0/engine/tests/muse_glimmer/fp64_top_results.csv)

## Muse-Glimmer

- The two-GPU planner budgets workspace, draft weights and attention history on each board. Compare like-for-like prompt, temperature, draft settings and context limits when measuring speed.
- Muse joins the Q4D4 bridge. GUI and CLI users can explicitly request local Q8_0 or range reads from a fixed Hugging Face revision. The remote host sees request offsets that depend on the input. Remote access stays off by default. Use a compatible Muse mHC adapter and a rank-aware Q4D4 map.
- BasinKV is experimental and disabled by default. Sparse attention can change generated tokens. Host history grows with sequence length. The SFQSA002 index also requires explicit selection.
- Compatible research paths enable light-cone selection and the residual control by default. The GPU checks apply only where those paths are implemented. The original image-capable Glimmer path remains available.

## 日本語

公式Strata v0.2.46を取り込みました。ベンチマーク画面から、標準版とランキング版の画像を端末内でPNGに書き出せます。Windowsの手動配布版では、アプリ内の自動更新を無効にし、ウィンドウ操作を使えるようにしています。

GUIとCLIで同じ統合エンジンを使えます。画像対応のMuseでは `--gpus 2` がGPUの台数を表します。研究版でGPU番号を列挙する `--gpus 0,1` やJuliettaの引数は、画像用オプションと分けて指定します。

公式StrataのCPU実装を比較専用に固定し、独自復号器と26形式・4,078,136要素で一致しました。公式側で比較できない11形式は独立したFP64参照で検証しました。

Windows x64 で初めて導入するときは、All-in-One ZIP を空のフォルダーに展開し、`Start-Strata.cmd` を実行してください。既存アプリを更新するときは、会話と設定を保全してから Strata を終了します。配布物は未署名です。実行前に同じリリースの `SHA256SUMS` と照合してください。

Universal の混合 GGUF 復号器を37形式に拡張しました。分割ファイルの番号・個数・総テンソル数と各テンソルの境界を検査します。48構成から選んだ標本で両GPUとも復号誤差はゼロでした。推論にはモデル固有の演算や変換への対応も必要です。

Muse の画像対応経路を維持し、GPUごとのメモリ配分を見直しました。Q4D4 のオンライン参照は明示的に選んだ場合にだけ有効になります。取得先には入力に応じた行の位置が伝わります。BasinKV は既定で無効です。スパース選択により出力が変わることがあり、履歴用のホストメモリは文脈長に応じて増えます。

[日本語の設定手順](https://github.com/zapabob/Strata/blob/v0.20.0/README.ja.md)
