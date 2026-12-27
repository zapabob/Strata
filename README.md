# Hakua / Strata

[日本語](README.ja.md) · [Deutsch](README.de.md) · [Español](README.es.md) · [Français](README.fr.md) · [Polski](README.pl.md) · [Português (Brasil)](README.pt-BR.md) · [简体中文](README.zh-CN.md)

Run local AI models on your PC, talk to them in **Chat**, manage downloads in **Models**, and watch memory use and generation speed in **Monitor**. Other apps and coding tools can connect through the local OpenAI- and Anthropic-compatible API in **Serving**.

[Downloads](https://github.com/zapabob/Strata/releases) · [v0.17.0 release notes](_docs/RELEASE_NOTES_v0.17.0.md) · [Hardware & models](docs/AI_REFERENCE.md) · [Troubleshooting](docs/TROUBLESHOOTING.md)

## What is new in v0.17.0

- **4-Token Strided Hyperbolic Interpolation + HorizonKV `SBOX-8` Sparse O(1) KV + `SalienceNeedleVault`**: Replaces naive 4-token centroid averaging with exact closed-form hyperbolic phase-aligned interpolation (`Z_4` / `M_4`, **4.41×10⁻¹⁰** error vs **2.17×10⁻²** centroid — **4.9×10⁷×** lower error), 4-way set-associative O(1) exact mid-context needle pinning (`SalienceNeedleVault`), and cleanroom MIT HorizonKV `QBox × KBox` (`SBOX-8`) Dual-Channel fixed-budget sparse cold recall (`ri=16` staggered refresh, bounded Host-RAM INT8 cold ring, `</think>` tombstoning, **0 B** VRAM growth across 3× GPU epoch rebases on RTX 3080 & RTX 5060 Ti).

- **Full 3-Way Upstream Sync (`Niko1221/Strata` v0.2.44 / engine 0.1.96)**: Integrates native 4-vendor **Hy4.1-Flash GGUF** (CUDA / HIP / Metal / SYCL, DFly2.1 + Vision, 30×512 SWA ring KV, 4K–1M context, `--parallel`), **NemoChonk GSQ-RCO** CUDA Stage 1 & 2 optimizations, and TUI/CLI download fixes while preserving all Hakua fork features and aligning to upstream APIs.
- **DSV4.1 Engram (N-gram) End-to-End GUI & CLI Wiring (GLM-5.4, Meta Glimmer & Qwen4)**: Connects `DeepSeek-V4.1-Flash-1214-engram-Q8_0.gguf_file` and BF16 Engram tables into **GLM-5.4** (`strata-glm54`), **Meta Glimmer / Muse-Glimmer** (`strata-glimmer`), and **Qwen4** across C++ runners, Desktop GUI (`NativeSettings`), and CLI (`--engram-dtype`, `--dsv41-shard3` / `--ngram-table`, `--engram-corr`).
- **O(1) Search + Prefill-Hidden Engram Read Overlap**: Adds a 4-way set-associative strict O(1) bounded row cache + persistent zero-spawn worker + non-blocking CUDA H2D stream (`engine/include/strata/core/o1_prefill_engram.hpp`), hiding **100.0%** of Engram read latency behind Layer 0 Prefill GEMMs (**0 µs** exposed wait, **512/512** warm O(1) hits, bit-exact on RTX 3080 & RTX 5060 Ti).
- **Cleanroom MIT CUDA 13.5 / C++20 Engineering & Revised Oracle GGUF Suite (`tools/`)**: Ships RTX 3080 (`sm_86`) Software **MXFP4 / NVFP4** inference (**201.5 / 279.1 GB/s** Decode GEMV, **69.9 TFLOPS** Prefill), 1-SM **GPU Soft-MCU** (**6.92×–8.09×** faster), **Strict Total-O(1) Hierarchical KV**, sanctioned RTX 3080 FP16-accum **105.8 TFLOPS** + L2 Persistence (**1472.7 GB/s**), and revised **Oracle GGUF** (`MXFP4`/`NVFP4`/`Engram`/`O1-prefill` inspection).
- **Asymmetric Multi-GPU & Download Stability**: Largest-VRAM-first GPU ordering for device-0-primary engines, clean `--draft` stripping when drafting is off, and thread-safe Windows JSONL download logging.

## Choose a Windows x64 package

The v0.17.0 desktop release is unsigned. Back up your chats and settings before updating. Check [hardware requirements](docs/AI_REFERENCE.md) and [model sizes](docs/MODELS.md) first. The All-in-One ZIP bundles both unified CUDA 13.5 engines (`flash_next` and `q4_lite`, covering all 15 supported model families for `sm_86` and `sm_120` NVIDIA GPUs) together with CUDA 13.5 runtime DLLs. GPU drivers and model weights are downloaded separately.

| Package | How to start |
| --- | --- |
| `Strata-All-in-One-v0.17.0-windows-x64-cuda135.zip` | Extract everything to a short local path, close Strata, and run `Start-Strata.cmd`. |
| `Strata-0.17.0-windows-x64-setup.exe` | Run the per-user installer for your Windows account, then open **Strata**. |
| `Strata-0.17.0-windows-x64-portable.zip` | Extract to a new local folder and open `Strata\strata-desktop.exe`. |

Before opening a package, download `SHA256SUMS` from the same release. Run the matching command in PowerShell inside your download folder and compare the full **Hash** value with `SHA256SUMS`.

```powershell
Get-FileHash .\Strata-All-in-One-v0.17.0-windows-x64-cuda135.zip -Algorithm SHA256
Get-FileHash .\Strata-0.17.0-windows-x64-setup.exe -Algorithm SHA256
Get-FileHash .\Strata-0.17.0-windows-x64-portable.zip -Algorithm SHA256
```

## Quick start

1. Open **Settings → Update engine** to install the engine for your GPU, then choose a compatible model in **Models**. Use **Settings** to adjust model preferences, **DSV4.1 Engram Q8_0 Bridge**, **Grammar MoE**, **O(1) Fast-Weight KV**, or [split work across multiple GPUs](docs/MULTI_GPU.md).
2. Open **Chat** and send a prompt. For image questions, select a vision-capable model and choose **+ → Take a photo**. Wait for the preview before pressing **Capture**; if the camera fails, try **Flip camera**.
3. Open **Monitor** to inspect VRAM/RAM use and request history. To connect another app, open **Serving** and copy the local endpoint. Keep `127.0.0.1` for access from this PC only.

## Ubuntu 24.04 x86_64

Ubuntu packages are not included in the v0.17.0 release; build them on Ubuntu 24.04 with `tools/release/build_ubuntu.py`. An Ubuntu All-in-One archive bundles the browser UI, Node, Control, and both CUDA 13.5 engines (`flash_next` and `q4_lite`).

```sh
archive=Strata-All-in-One-v0.17.0-ubuntu-x86_64-cuda135.tar.gz
grep -F "  $archive" SHA256SUMS | sha256sum --check --strict - &&
mkdir strata-0.17.0 &&
tar -xzf "$archive" -C strata-0.17.0 &&
./strata-0.17.0/start-strata.sh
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

Playwright checks **Chat**, **Models**, **Settings**, **Monitor**, and **Serving**, plus Hakua chat and camera capture using a simulated video stream. Real GPU inference requires separate hardware validation; see the [experimental GLM-5.4 CUDA tests](engine/tests/glm54/README.md) and the [Cleanroom Oracle Reference Suite](tools/oracle/README.md).

[Terminal](docs/TERMINAL_LAUNCH.md) · [Source setup](docs/SOURCE_INSTALL.md) · [Upstream Strata](https://github.com/Niko1221/Strata) · [MIT license](LICENSE)

Model licenses apply separately.
