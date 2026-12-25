# Hakua / Strata

[日本語](README.ja.md) · [Deutsch](README.de.md) · [Español](README.es.md) · [Français](README.fr.md) · [Polski](README.pl.md) · [Português (Brasil)](README.pt-BR.md) · [简体中文](README.zh-CN.md)

Run local AI models on your PC, talk to them in **Chat**, manage downloads in **Models**, and watch memory use and generation speed in **Monitor**. Other apps and coding tools can connect through the local OpenAI- and Anthropic-compatible API in **Serving**.

[Downloads](https://github.com/zapabob/Strata/releases) · [v0.14.2 release notes](_docs/RELEASE_NOTES_v0.14.2.md) · [Hardware & models](docs/AI_REFERENCE.md) · [Troubleshooting](docs/TROUBLESHOOTING.md)

## What is new in v0.14.2

- **Upstream v0.2.42 integration**: Ships the updated model catalog including **NemoChonk-Nano-95B-A7B** (five official ISTA-DASLab GSQ-RCO packs plus `IQ1_S`), **DeepSeek-V4.1-Flash-1214** (both runners retained, asymmetric multi-GPU peer mode, and CUDA decode graphs), **Qwen4-35B-A3B**, **Qwen3.8-Flash-Next**, **Hy4-Flash**, **Muse-Glimmer 1.5 30B**, **Ling-3.2-Air**, and **Inkling 2 Mini**.
- **Hakua Desktop Hub & GPU routing**: Integrated desktop Hub downloads, unified CUDA engine targets, aligned multi-GPU identity and parallel serving, and optional Julietta draft support.
- **Camera capture in Chat**: **+ → Take a photo** waits for the first video frame before enabling **Capture**, resets cleanly on **Flip camera**, and attaches the frame as a JPEG.
- **Larger API context windows**: Direct OpenAI and Claude connections use each model's context window for chat history, meters, and agent routing, allowing more than 40 messages when they fit.
- **Windows reliability fixes**: Fresh sampling seeds, clearer engine exit diagnostics, and cleaner slot-log collection on Windows.

## Choose a Windows x64 package

The v0.14.2 desktop release is unsigned. Back up your chats and settings before updating. Check [hardware requirements](docs/AI_REFERENCE.md) and [model sizes](docs/MODELS.md) first. The All-in-One ZIP bundles both unified CUDA 13.5 engines (`flash_next` and `q4_lite`, covering all 15 supported model families for `sm_86` and `sm_120` NVIDIA GPUs) together with CUDA 13.5 runtime DLLs. GPU drivers and model weights are downloaded separately.

| Package | How to start |
| --- | --- |
| `Strata-All-in-One-v0.14.2-windows-x64-cuda135.zip` | Extract everything to a short local path, close Strata, and run `Start-Strata.cmd`. |
| `Strata-0.14.2-windows-x64-setup.exe` | Run the per-user installer for your Windows account, then open **Strata**. |
| `Strata-0.14.2-windows-x64-portable.zip` | Extract to a new local folder and open `Strata\strata-desktop.exe`. |

Before opening a package, download `SHA256SUMS` from the same release. Run the matching command in PowerShell inside your download folder and compare the full **Hash** value with `SHA256SUMS`.

```powershell
Get-FileHash .\Strata-All-in-One-v0.14.2-windows-x64-cuda135.zip -Algorithm SHA256
Get-FileHash .\Strata-0.14.2-windows-x64-setup.exe -Algorithm SHA256
Get-FileHash .\Strata-0.14.2-windows-x64-portable.zip -Algorithm SHA256
```

## Quick start

1. Open **Settings → Update engine** to install the engine for your GPU, then choose a compatible model in **Models**. Use **Settings** to adjust model preferences or [split work across multiple GPUs](docs/MULTI_GPU.md).
2. Open **Chat** and send a prompt. For image questions, select a vision-capable model and choose **+ → Take a photo**. Wait for the preview before pressing **Capture**; if the camera fails, try **Flip camera**.
3. Open **Monitor** to inspect VRAM/RAM use and request history. To connect another app, open **Serving** and copy the local endpoint. Keep `127.0.0.1` for access from this PC only.

## Ubuntu 24.04 x86_64

Ubuntu packages are not included in the v0.14.2 release; build them on Ubuntu 24.04 with `tools/release/build_ubuntu.py`. An Ubuntu All-in-One archive bundles the browser UI, Node, Control, and both CUDA 13.5 engines (`flash_next` and `q4_lite`).

```sh
archive=Strata-All-in-One-v0.14.2-ubuntu-x86_64-cuda135.tar.gz
grep -F "  $archive" SHA256SUMS | sha256sum --check --strict - &&
mkdir strata-0.14.2 &&
tar -xzf "$archive" -C strata-0.14.2 &&
./strata-0.14.2/start-strata.sh
```

Open `http://127.0.0.1:8791` on that PC and keep the terminal open while using Strata (press `Ctrl+C` to stop).

## Run the GUI regression tests

Use Node and Edge or Chromium. From `app/host`, run the following in PowerShell:

```powershell
npm ci
npm run typecheck
npm run build
node tests/browser/camera-capture.mjs
node tests/browser/hakua-nav-regression.mjs
npm run serve
```

Leave the host running. In another terminal in `app/host`, run `node scripts/pw-real-e2e.mjs` (set `STRATA_URL` if the host is not on `http://127.0.0.1:8791`).

Playwright checks **Chat**, **Models**, **Settings**, **Monitor**, and **Serving**, plus Hakua chat and camera capture using a simulated video stream. Real GPU inference requires separate hardware validation; see the [experimental GLM-5.4 CUDA tests](engine/tests/glm54/README.md).

[Terminal](docs/TERMINAL_LAUNCH.md) · [Source setup](docs/SOURCE_INSTALL.md) · [Upstream Strata](https://github.com/Niko1221/Strata) · [MIT license](LICENSE)

Model licenses apply separately.
