# Hakua / Strata

[日本語](README.ja.md) · [Deutsch](README.de.md) · [Español](README.es.md) · [Français](README.fr.md) · [Polski](README.pl.md) · [Português do Brasil](README.pt-BR.md) · [简体中文](README.zh-CN.md)

**[Muse TP2 Patch 2 (ZIP)](https://github.com/zapabob/Strata/releases/download/tp2-patch-2-0.20.1/Strata-v0.20.1-TP2-Patch-2-windows-x64.zip)** Unsigned v0.20.1 update for Muse CHiPS UD-IQ4_XS on Windows CUDA 13. Close Strata, extract beside strata-desktop.exe and run Strata-TP2.cmd. Choose C to check, A to apply or R to restore. The 0.20.2 source version is in development.

SHA-256 `aaf85b9819a18a3cd59e9f98a808fa546b081db542602a0212f8ceee18f5414c`

**Windows v0.20.1 · [Discover Patch 1 (ZIP)](https://raw.githubusercontent.com/zapabob/Strata/refs/tags/discover-patch-1-0.20.1/tools/release/discover-patch/Strata-v0.20.1-Discover-Patch-1-windows-x64.zip)** fixes a crash when a model family has no available versions. Close Strata and extract both scripts beside the installed `strata-desktop.exe`. Run `Strata-Discover.cmd` and select **A** to apply, **C** to check or **R** to restore. This unsigned patch is separate from the original downloads.

SHA-256 `04aaf6a21c4077cb23f48ac69c56c19622cdf5997563e170fcc8f80b11430d7f`

Hakua runs models locally through Strata's desktop app, terminal and HTTP API. Use **Chat** for a first conversation, **Serving** for the local endpoint and **Monitor** to see memory, prompt processing and generation speed separately.

[Published downloads](https://github.com/zapabob/Strata/releases/latest) | [Hardware and models](docs/AI_REFERENCE.md) | [Troubleshooting](docs/TROUBLESHOOTING.md)

**Windows x64** · For a new installation, choose the [All-in-One ZIP](https://github.com/zapabob/Strata/releases/download/v0.20.1/Strata-All-in-One-v0.20.1-windows-x64-cuda135.zip). It includes the desktop app, CLI and both CUDA engine builds. See [installation and checksum verification](#get-started-on-windows-x64).

## What changed in 0.20.1

This release integrates [upstream 0.2.47](https://github.com/Niko1221/Strata/releases/tag/v0.2.47). During launch planning, Strata reuses catalogue lookups while retaining per-model context limits and GPU roles. The Models page can recover from an incomplete catalogue. The 0.20.0 catalogue fix is already included.

| Workflow | What to expect |
| --- | --- |
| Change a model's settings | Save supported context and runtime changes locally. A running model may need a restart. Hakua keeps its per-model context overrides and dedicated runtime checks. |
| Move a model drive | Remove an orphaned entry if its drive is missing. Keep your original GGUF files when removing a custom registration. |
| Load Qwen4 or Muse-Glimmer | Check split-shard headers before choosing a loading route. Keep the Muse drafter selection and use the vision runner for images. |
| Tune inference | Compare benchmark PNGs with the same model, prompt, context, drafting mode and temperature. See the mixed GGUF checks and experimental settings below. |

## Get started on Windows x64

Check that the release lists the exact filename before downloading. Choose one package. The Windows files are unsigned. Install the NVIDIA driver separately and provide your own model weights.

| Package | When to use it |
| --- | --- |
| `Strata-All-in-One-v0.20.1-windows-x64-cuda135.zip` | **App and CUDA 13.5 engines.** Close Strata. Extract everything to a short local path and run `Start-Strata.cmd`. Setup creates a per-user copy on first launch. |
| `Strata-0.20.2-windows-x64-setup.exe` | **Update the desktop app.** Back up chats and settings, close Strata and select your current installation folder. Install the engine separately. |
| `Strata-0.20.2-windows-x64-portable.zip` | **Portable app.** Extract the entire archive to a fresh folder and run `strata-desktop.exe`. Install the engine separately. |

The All-in-One archive contains two builds of the unified engine. Control selects the appropriate model geometry, `flash_next` or `q4_lite`. Both builds include Muse-Glimmer. For the image runner, use `strata.exe --family muse-glimmer --glimmer-image` followed by the runner options. A separate Glimmer download is unnecessary.

Before opening the file, compare its entire SHA-256 hash with the entry for that filename in `SHA256SUMS` from the same release. This PowerShell example checks the All-in-One ZIP.

```powershell
Get-FileHash .\Strata-All-in-One-v0.20.1-windows-x64-cuda135.zip -Algorithm SHA256
```

## Your first conversation

1. In **Models**, select a compatible model or import a local GGUF. Check free memory on each GPU and in system RAM.
2. In **Chat**, send a short prompt. For images, choose a vision model and its matching projector in **Settings**, then attach the image.
3. For another app, copy the address and model ID from **Serving**. Keep `127.0.0.1` for access from this PC.

## Mixed GGUF files in 0.20.1

The Universal decoder built with CMake reads **37 tensor storage formats**. A file named `Q4_K_M` can contain `Q6_K` tensors too. The reader checks each tensor’s type, dimensions and byte range within its own shard.

An independent FP64 decoder checks samples of stored weights. This test cannot measure the error introduced by quantizing the original model. Full inference also depends on the model architecture and any required transforms. Use a compatible dedicated engine for Gyro or Prism models that require rotated activations.

In the unified engine, `--tp 0` requests a layer split for Muse-Glimmer. Hakua’s C11, C++20 and CUDA 13.5 code decodes each tensor according to its own type. The [comparison with Strata and FP64](engine/tests/muse_glimmer/strata_oracle/README.md) covers 37 formats against FP64 and 26 against the pinned Strata CPU paths.

[Supported formats and limits](engine/src/universal_gguf/ORACLE_LAYERS.md) · [Reproduce the FP64 audit](engine/tests/muse_glimmer/FP64_AUDIT.md)

## Terminal

With `strata` on your path, preview a Muse-Glimmer launch. The first command leaves Engram off and starts no inference. The second reports the current server status.

```sh
strata launch --plan --family glimmer --parallel 1 --engram-dtype off
strata launch --status
```

### Muse-Glimmer and Q4D4

In **Settings → DSV4.1 Engram source**, leave **Off** for ordinary use. Choose **Local Q8_0** to read a local table. Only **Hugging Face Q8_0 (range reads)** requests rows over HTTPS from a pinned revision. The service sees which rows your input selects.

Set `--parallel 1` and supply a matching Muse mHC adapter. Supply a Q4D4 map with tokenization ranks unless the adapter already embeds one. Replace the example paths with your files. The plan below previews the online option.

```sh
strata launch --plan --family glimmer --parallel 1 --engram-dtype hf-q8 --engram-corr "muse-adapter.gguf" --q4d4-map "muse.q4d4"
```

Review the plan, including any model or engine downloads. Remove `--plan` only when you are ready to launch. To turn Engram off, omit both file options and launch with `--engram-dtype off`.

### Experimental settings

- **Muse resident KV (BasinKV)** is off by default. `--resident-kv all` scores all eligible pages. `--resident-kv rotate256` checks up to 256 per head per step. Both use sparse attention and INT8 history in host RAM, so answers may change and RAM use grows with context. Use one session, Auto or FP16 KV, and disable drafting, lookahead and the QSA index. Use `--resident-kv off` for a baseline.
- **Light-cone selection** and **doubly stochastic residual mixing** default to on for compatible QSA and four-stream layers respectively. To compare, add `--hp-lightcone off --hp-residual off` to the launch command.

### QSA indexer

The optional [`MGQSA001`](docs/MUSE_MOE4.md#qsa-indexer) and `SFQSA002` indexes are separate formats. The native `strata-glimmer` engine accepts `--qsa-index FILE`. For `SFQSA002` use one session without drafting or lookahead. Compare with `--qsa-index off` on the same prompt.

## Build and verify

From the repository root, run `python tools/check`. In `app/host`, run `npm ci`, `npm run typecheck`, `npm test` and `npm run build`. Browser checks and GPU inference tests cover different behavior.

[Terminal](docs/TERMINAL_LAUNCH.md) · [Source setup](docs/SOURCE_INSTALL.md) · [Multiple GPUs](docs/MULTI_GPU.md) · [Upstream Strata](https://github.com/Niko1221/Strata) · [MIT license](LICENSE)

Model weights and bundled dependencies have separate licenses.

## [Windows v0.20.0 catalogue patch 1 (ZIP)](https://raw.githubusercontent.com/zapabob/Strata/refs/tags/catalog-patch-1-0.20.0/tools/release/catalog-patch/Strata-v0.20.0-Catalog-Patch-1-windows-x64.zip)

**For 0.20.0 only.** The fix ships with 0.20.1. Skip this patch on newer versions.

If Models fails to open when the catalogue is incomplete, close Strata and extract both scripts beside `strata-desktop.exe`. Run `Strata-Catalog.cmd` and press **A** to apply, **C** to check or **R** to restore. Restart after **PATCHED** appears. This unsigned patch changes one UI file. The original v0.20.0 downloads do not include it.

ZIP SHA-256 `23fcd113c7ee26e9f55b91a1e189c128d1e6dc6c46bb8a4aae7bee6cf1b49c53`
