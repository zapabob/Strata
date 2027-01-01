# Hakua / Strata

[日本語](README.ja.md) · [Deutsch](README.de.md) · [Español](README.es.md) · [Français](README.fr.md) · [Polski](README.pl.md) · [Português do Brasil](README.pt-BR.md) · [简体中文](README.zh-CN.md)

Run models locally through the desktop app, CLI or HTTP API. Start a conversation in **Chat**, open **Serving** for the local endpoint and use **Monitor** to compare memory use, prompt processing and generation speed.

**Windows x64 · v0.21.0** · [All-in-One ZIP](https://github.com/zapabob/Strata/releases/download/v0.21.0/Strata-All-in-One-v0.21.0-windows-x64-cuda135.zip) · [Desktop and CLI setup](https://github.com/zapabob/Strata/releases/download/v0.21.0/Strata-0.21.0-windows-x64-setup.exe) · [Release notes](https://github.com/zapabob/Strata/releases/tag/v0.21.0)

Choose the ZIP for a first installation or to update both Flash and Q4 Lite engines. Setup updates the desktop app and CLI in place. Both downloads are unsigned. [Installation and checksums](#get-started-on-windows-x64) · [Hardware and models](docs/AI_REFERENCE.md) · [Troubleshooting](docs/TROUBLESHOOTING.md)

## What changed in 0.21.0

Built on [upstream 0.2.48](https://github.com/Niko1221/Strata/releases/tag/v0.2.48), this release brings the updated model catalogue and serving fixes to both engine configurations. It retains Muse TP2, the Flash and Q4 Lite launch paths, and local memory controls.

The Windows All-in-One includes the CUDA picture reader with both Flash and Q4 Lite. It supports SM 86 and SM 120. For supported Qwen models, select the matching vision projector (mmproj). Muse uses its own Glimmer vision path. Model weights and projectors are separate downloads.

- **Local memory**. In Hakua Chat, select read access for a turn to include your managed SOUL.md and MEMORY.md. Saving a summary is a separate choice.
- **Long chats**. Settings → Chat → Chat context → Summarize older messages controls automatic compaction. The optional 20% target keeps recent messages and instructions.
- **Cloud connections on Windows**. The desktop moves API keys into per-user environment variables and stores only references after verifying the migration. These variables are unencrypted. Keep your old profile private if migration fails. Moving the data directory requires entering keys again.

**Upgrading from 0.20.1** · Both fixes are included. If you applied TP2 Patch 2, close Strata and select **R** in `Strata-TP2.cmd` to restore normal engine selection before updating.

| Workflow | What to expect |
| --- | --- |
| Change a model's settings | Save supported context and runtime changes locally. A running model may need a restart. Hakua keeps its per-model context overrides and dedicated runtime checks. |
| Move a model drive | Remove an orphaned entry if its drive is missing. Keep your original GGUF files when removing a custom registration. |
| Load Qwen4 or Muse-Glimmer | Check split-shard headers before choosing a loading route. Keep the Muse drafter selection and use the vision runner for images. |
| Tune inference | Compare benchmark PNGs with the same model, prompt, context, drafting mode and temperature. See the mixed GGUF checks and experimental settings below. |

### Muse on two GPUs

We tested two Muse-Glimmer 1.5 30B models on an RTX 5060 Ti and RTX 3080 with TP2, a Q4_K DFlash draft and a 32K context. Each completed one run of the upstream community benchmark without failures or skips. CHiPS UD-IQ4_XS decoded at a median 35.9 tokens/s across three short chats and processed a 16,212-token prompt at 399.9 tokens/s. Cyber Q4_K_M reached 36.2 and 400.7 tokens/s respectively. These local runs measure throughput only.

DFlash accepted 207 of 1,339 proposed tokens across the three chats. The figures above come from one run of the upstream community benchmark.

## Get started on Windows x64

Check that the release lists the exact filename before downloading. Choose one package. The Windows files are unsigned. Install the NVIDIA driver separately and provide your own model weights.

| Package | When to use it |
| --- | --- |
| `Strata-All-in-One-v0.21.0-windows-x64-cuda135.zip` | **App and CUDA 13.5 engines.** Close Strata. Extract everything to a short local path and run `Start-Strata.cmd`. Setup creates a per-user copy on first launch. |
| `Strata-0.21.0-windows-x64-setup.exe` | **Update the desktop app.** Back up chats and settings, close Strata and select your current installation folder. Install the engine separately. |
| `Strata-0.21.0-windows-x64-portable.zip` | **Portable app.** Extract the entire archive to a fresh folder and run `strata-desktop.exe`. Install the engine separately. |

The All-in-One archive contains two builds of the unified engine. Control selects the appropriate model geometry, `flash_next` or `q4_lite`. Both builds include Muse-Glimmer. For the image runner, use `strata.exe --family muse-glimmer --glimmer-image` followed by the runner options. A separate Glimmer download is unnecessary.

Before opening the file, compare its entire SHA-256 hash with the entry for that filename in `SHA256SUMS` from the same release. This PowerShell example checks the All-in-One ZIP.

```powershell
Get-FileHash .\Strata-All-in-One-v0.21.0-windows-x64-cuda135.zip -Algorithm SHA256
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
