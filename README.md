# Hakua / Strata

[日本語](README.ja.md) · [Deutsch](README.de.md) · [Español](README.es.md) · [Français](README.fr.md) · [Polski](README.pl.md) · [Português do Brasil](README.pt-BR.md) · [简体中文](README.zh-CN.md)

Run a language model on your PC, attach images to a conversation, or serve the same model to another application. The desktop and terminal share model settings. **Monitor** shows memory use, prompt processing and generation speed.

[Download v0.19.0](https://github.com/zapabob/Strata/releases/tag/v0.19.0) · [Release notes](_docs/RELEASE_NOTES_v0.19.0.md) · [Hardware and models](docs/AI_REFERENCE.md) · [Troubleshooting](docs/TROUBLESHOOTING.md)

## Get started on Windows

Choose **one** package. The Windows x64 builds are unsigned. Model weights are separate.

| If you want to… | Choose | Then |
| --- | --- | --- |
| Start with the CUDA 13.5 engines included | [All-in-One ZIP](https://github.com/zapabob/Strata/releases/download/v0.19.0/Strata-All-in-One-v0.19.0-windows-x64-cuda135.zip) | Extract into an empty folder with a short path. Close Strata and run `Start-Strata.cmd`. |
| Update an existing desktop installation | [Windows installer](https://github.com/zapabob/Strata/releases/download/v0.19.0/Strata-0.19.0-windows-x64-setup.exe) | Back up your chats and settings, close Strata and reuse your installation folder. |
| Keep the desktop in its own directory | [Portable ZIP](https://github.com/zapabob/Strata/releases/download/v0.19.0/Strata-0.19.0-windows-x64-portable.zip) | Extract the whole archive, then start `strata-desktop.exe`. |

Compare the file's SHA-256 with [SHA256SUMS](https://github.com/zapabob/Strata/releases/download/v0.19.0/SHA256SUMS) before running it. For the installer, use PowerShell.

```powershell
Get-FileHash .\Strata-All-in-One-v0.19.0-windows-x64-cuda135.zip -Algorithm SHA256
```

1. Open **Models**, choose a model that fits your GPU and RAM, or import a compatible GGUF. The installer and portable app use separate engine components.
2. Open **Chat** and send a short prompt. For images, select the matching projector and attach a file. If no image control appears, check the model and engine in **Settings**.
3. To connect a local client, copy the address and model ID from **Serving**. Keep the server on `127.0.0.1` for access from this PC.

## What changed in 0.19.0

**Muse-Glimmer 2-GPU Windows WDDM Pseudo-P2P & Pseudo-SLI Asymmetric FFN TP2.** On heterogeneous Windows WDDM dual-GPU setups where native `cudaDeviceEnablePeerAccess` is unavailable (e.g. RTX 3080 10 GB `sm_86` 760 GB/s + RTX 5060 Ti 16 GB `sm_120` 448 GB/s), `strata-glimmer` now combines:

- **Pseudo-GPU P2P (`glimmer_pseudo_p2p.cu`)**: Portable mapped zero-copy pinned memory (`cudaHostAllocMapped | cudaHostAllocPortable`) with system-scope acquire/release atomics (`st.release.sys` / `ld.acquire.sys` + `__threadfence_system()`) and immediate WDDM `cudaStreamQuery` flushes, captured directly inside per-device CUDA Graphs (`graph_dev0` + `graph_dev1`).
- **Pseudo-SLI Asymmetric FFN TP2**: Shards all 52 layers' 78 FFN superblock groups across both GPUs in proportion to effective bandwidth (e.g. 52/78 on RTX 3080 + 26/78 on RTX 5060 Ti = 1,208 GB/s combined), broadcasting pre-quantized `Q8_1` activations in a single fused CTA kernel (44% less PCIe traffic than BF16, zero peer re-quantization).
- **2-GPU Planner & Heterogeneous Feature Fixes**: Keeps the DFlash-2 selector on GPU whenever combined dual-GPU VRAM exceeds 16.5 GiB (eliminating ~230 ms/round CPU stalls), balances layer cuts by measured GPU memory bandwidth, and enables per-device `sm_86` tiled + `sm_120` NVFP4/FP8 prefill simultaneously.

Measured on **RTX 3080 10 GB + RTX 5060 Ti 16 GB** (`Muse-Glimmer-1.5-30B-CHiPS-Abliterated-UD-IQ4_XS.gguf` + `dflash-Muse-Glimmer-1.5-30B-Q4_K.gguf`, Windows 11, CUDA 13.5, `--gpus 2 --ctx 8192 --kv q8_0 --temp 0`):

| Workload (256 gen tok) | Default 0.15.0 Baseline | 0.18.0 Tuned Baseline | **0.19.0 Pseudo-SLI TP2 + Pseudo-P2P** | Notes |
| --- | --- | --- | --- | --- |
| Code generation (`draft-k=7`) | `13.92 tok/s` (`pp=5049ms`) | `56.13 tok/s` (`avg_target=44.2ms`) | **`59.41 tok/s`** (`avg_target=38.8ms`, `pp=226ms`) | -17% verify latency, 4.27× vs default |
| Class refactoring (`draft-k=15, muse`) | — | `102.88 tok/s` (PP Graphs) | **`126.61 tok/s`** (`pp=950ms`) | +23% vs PP Graphs |
| Coding-agent edit (`draft-k=15, muse`) | — | `avg_target=88.8ms` (`pp=1163ms`) | **`171.5–216.7 tok/s`** (BF16) / **`202.09 tok/s`** (FP32) | 256/256 bit-exact greedy parity in FP32 mode (`GLIMMER_PSEUDO_P2P_FP32=1`) |

Opt-out / tuning environment variables: `GLIMMER_PSEUDO_SLI=0` (disable TP2), `GLIMMER_PSEUDO_P2P=0` (fallback to pinned DMA), `GLIMMER_PSEUDO_P2P_FP32=1` (bit-exact FP32 reduce), `GLIMMER_PSEUDO_SLI_DEV0_GROUPS=N` (manual GPU 0 FFN group count).

**Previous 0.18.0 highlights.** Shared Muse-Glimmer lookahead (`auto` / `muse`), DeepSeek Engram (`hf-q8` / local table), and experimental `--muse-log-pages` KV history remain available.

## Terminal

With the [Terminal](docs/TERMINAL_LAUNCH.md) on your path, preview a launch first. The plan does not start inference.

```sh
strata launch --plan --family glimmer --glimmer-lookahead auto
strata launch --status
```

## Build and verify

See [source setup](docs/SOURCE_INSTALL.md), [multi-GPU placement](docs/MULTI_GPU.md) and [Windows release instructions](docs/HAKUA_RELEASE.md). To check the desktop from `app/host`, run `npm ci`, `npm run typecheck`, `npm test` and `npm run build`. From the repository root, `python tools/check` runs the project checks for available toolchains.

[Upstream Strata](https://github.com/Niko1221/Strata) · [MIT license](LICENSE) · Model and bundled dependency licenses apply separately.
