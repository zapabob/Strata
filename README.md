# Hakua / Strata

[日本語](README.ja.md) · [Deutsch](README.de.md) · [Español](README.es.md) · [Français](README.fr.md) · [Polski](README.pl.md) · [Português (Brasil)](README.pt-BR.md) · [简体中文](README.zh-CN.md)

Run local AI models on your PC, talk to them in **Chat**, manage downloads in **Models**, and watch memory use and generation speed in **Monitor**. Other apps and coding tools can connect through the local OpenAI- and Anthropic-compatible API in **Serving**.

[Downloads](https://github.com/zapabob/Strata/releases) · [v0.15.0 release notes](_docs/RELEASE_NOTES_v0.15.0.md) · [Hardware & models](docs/AI_REFERENCE.md) · [Troubleshooting](docs/TROUBLESHOOTING.md)

## What is new in v0.15.0

- **Cleanroom Oracle Reference Suite (`tools/oracle/`)**: End-to-end cleanroom mathematical reference covering upstream + Hakua catalogs (GSO/RSQ, DFlash2, MTP, QSA, DSA, Loop/Layer-Repeat, FlashAttention-4, CHiPS, Q4-Lite, GLM-5.4, Muse-Glimmer, Inkling 2, NemoChonk) across **Python**, **C11**, **C++20**, and **CUDA 13.5 + Tensor Core** (`sm_86` / `sm_120`), plus **cross-quant / mixed-quant tokenizer-matched verification** (same tokenizer across different quantization types or mixed-precision layers).
- **DSV4.1 BF16 / Q8_0 Engram Bridge (GUI & CLI)**: Wired the `tools/ds4_to_qwen4_engram/` conversion circuit into both **GUI Advanced Settings** and **CLI** (`--engram-bridge bf16|q8`, `--engram-corr`, `--dsv41-shard3`) for **Muse-Glimmer 1.5 30B**, **GLM-5.4**, and **Qwen4** (`q4_lite`).
- **Grammar MoE Routing (GUI & CLI)**: Wired Mixture-of-Experts GBNF grammar routing (`--grammar-moe`, `--grammar-moe-experts`, built-in `json` / `code` / `math` / `tool` plus custom `name=path.gbnf`) into both **GUI** and **CLI**.
- **Cleanroom O(1) Fast-Weight KV-Cache & Fail-Closed SPILL (All 15 Engines, MIT)**: Added original MIT C++20 + CUDA 13.5 `FastWeightKvLayer` (`strata_core` / `strata_kernels`) with trust-region Delta-Rule online updates, habituation decay, intrinsic-salience anchor retention, `O(ΔL)` incremental diff prefill, and fail-closed `SPILL` escalation to exact `O(L)` KV, wired into both **GUI** and **CLI** (`--fast-weight-kv`, `--fast-weight-kv-mib`, `--fast-weight-anchors`, `--fast-weight-kv-selftest`).
- **UI, Feed, Installer & Engine Build Fixes**:
  - Fixed duplicate Japanese particle `"の の RAM + VRAM"` in `VersionPicker` and regex mismatch `"Downloading the model 個のファイル"` across all 10 locales.
  - Added automatic HTTP 404 fallback in `strata_control.feed` from fork releases to upstream signed `strata-feed.json` (still strictly verified against trusted Ed25519 keys).
  - Fixed NSIS silent fresh install (`/S`) exit code 2 when `$INSTDIR` does not yet exist.
  - Hardened `tools/build_hakua_engine.mjs` against Windows Defender first-scan timeouts and duplicate MSVC `/LINKREPRO` libs, and fixed `camera-capture.mjs` on non-English OS locales.

## Choose a Windows x64 package

The v0.15.0 desktop release is unsigned. Back up your chats and settings before updating. Check [hardware requirements](docs/AI_REFERENCE.md) and [model sizes](docs/MODELS.md) first. The All-in-One ZIP bundles both unified CUDA 13.5 engines (`flash_next` and `q4_lite`, covering all 15 supported model families for `sm_86` and `sm_120` NVIDIA GPUs) together with CUDA 13.5 runtime DLLs. GPU drivers and model weights are downloaded separately.

| Package | How to start |
| --- | --- |
| `Strata-All-in-One-v0.15.0-windows-x64-cuda135.zip` | Extract everything to a short local path, close Strata, and run `Start-Strata.cmd`. |
| `Strata-0.15.0-windows-x64-setup.exe` | Run the per-user installer for your Windows account, then open **Strata**. |
| `Strata-0.15.0-windows-x64-portable.zip` | Extract to a new local folder and open `Strata\strata-desktop.exe`. |

Before opening a package, download `SHA256SUMS` from the same release. Run the matching command in PowerShell inside your download folder and compare the full **Hash** value with `SHA256SUMS`.

```powershell
Get-FileHash .\Strata-All-in-One-v0.15.0-windows-x64-cuda135.zip -Algorithm SHA256
Get-FileHash .\Strata-0.15.0-windows-x64-setup.exe -Algorithm SHA256
Get-FileHash .\Strata-0.15.0-windows-x64-portable.zip -Algorithm SHA256
```

## Quick start

1. Open **Settings → Update engine** to install the engine for your GPU, then choose a compatible model in **Models**. Use **Settings** to adjust model preferences, **DSV4.1 Engram Bridge**, **Grammar MoE**, or [split work across multiple GPUs](docs/MULTI_GPU.md).
2. Open **Chat** and send a prompt. For image questions, select a vision-capable model and choose **+ → Take a photo**. Wait for the preview before pressing **Capture**; if the camera fails, try **Flip camera**.
3. Open **Monitor** to inspect VRAM/RAM use and request history. To connect another app, open **Serving** and copy the local endpoint. Keep `127.0.0.1` for access from this PC only.

## Ubuntu 24.04 x86_64

Ubuntu packages are not included in the v0.15.0 release; build them on Ubuntu 24.04 with `tools/release/build_ubuntu.py`. An Ubuntu All-in-One archive bundles the browser UI, Node, Control, and both CUDA 13.5 engines (`flash_next` and `q4_lite`).

```sh
archive=Strata-All-in-One-v0.15.0-ubuntu-x86_64-cuda135.tar.gz
grep -F "  $archive" SHA256SUMS | sha256sum --check --strict - &&
mkdir strata-0.15.0 &&
tar -xzf "$archive" -C strata-0.15.0 &&
./strata-0.15.0/start-strata.sh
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
