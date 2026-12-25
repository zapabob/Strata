# Hakua / Strata v0.14.2 — Windows x64 release

Hakua / Strata v0.14.2 brings the upstream **v0.2.42** catalog and engine updates together with Hakua's desktop Hub downloads, unified CUDA targets, camera capture retry, expanded OpenAI/Claude context budgets, and Windows runtime stability fixes.

## Highlights

- **Upstream v0.2.42 merge**: Includes **NemoChonk-Nano-95B-A7B** (five official ISTA-DASLab GSQ-RCO GGUFs + cleanroom `IQ1_S`), **DeepSeek-V4.1-Flash-1214** (both runners retained, `--gpu-mode peer` asymmetric multi-GPU, `--decode-graphs`), **Qwen4-35B-A3B**, **Qwen3.8-Flash-Next**, **Hy4-Flash**, **Muse-Glimmer 1.5 30B**, **Ling-3.2-Air**, and **Inkling 2 Mini**.
- **Hakua Desktop Hub & GPU routing**: Integrated desktop Hub downloads, unified CUDA targets, aligned GPU identity and parallel serving, and optional Julietta draft support.
- **Camera capture**: The camera dialog waits for the first video frame before enabling **Capture**, resets cleanly on **Flip camera**, and attaches the photo as a JPEG.
- **API context windows**: Direct OpenAI and Claude connections use the model's reported or documented context window for chat history, meters, and agent routing, allowing more than 40 messages when they fit.
- **Windows fixes**: Fresh sampling seeds on Windows, upstream engine exit diagnostics, and cleaner Inkling harness slot-log collection.

## Windows downloads

| File | How to start |
| --- | --- |
| `Strata-0.14.2-windows-x64-setup.exe` | Run the per-user installer, then open **Strata**. |
| `Strata-0.14.2-windows-x64-portable.zip` | Extract to a new local folder and run `Strata\strata-desktop.exe`. |
| `SHA256SUMS` | Compare each download with its SHA-256 row before opening it. |

The installer and portable ZIP do not bundle the GPU engine: use **Settings → Update engine** to install the engine for your GPU. These manual builds are unsigned; back up settings and chats before updating. Install GPU drivers and download model weights separately.

## Ubuntu 24.04

Ubuntu packages are not included in this release. Build them on Ubuntu 24.04 with `tools/release/build_ubuntu.py`.
