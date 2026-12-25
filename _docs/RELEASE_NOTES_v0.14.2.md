# Hakua / Strata v0.14.2 — Windows x64 release (with CUDA 13.5 All-in-One)

Hakua / Strata v0.14.2 brings the upstream **v0.2.42** catalog and engine updates together with Hakua's desktop Hub downloads, unified CUDA 13.5 engines covering all 15 supported model families, camera capture retry, expanded OpenAI/Claude context budgets, and Windows runtime stability fixes.

## Highlights

- **Unified CUDA 13.5 engines (`flash_next` & `q4_lite`, `sm_86` + `sm_120`)**: Both unified `strata.exe` geometries are built at v0.14.2 and bundled in the Windows All-in-One ZIP, covering all 15 families: `qwen4exp`, `qwen35moe`, `hy_v4_flash`, `qwen35`, `nemochonk`, `muse-glimmer`, `deepseek41`, `ncx`, `ling32`, `hy4`, `inkling2`, `ergo`, `universal`, `glm54`, and `q4_lite`.
- **Upstream v0.2.42 merge**: Includes **NemoChonk-Nano-95B-A7B** (five official ISTA-DASLab GSQ-RCO GGUFs + cleanroom `IQ1_S`), **DeepSeek-V4.1-Flash-1214** (both runners retained, `--gpu-mode peer` asymmetric multi-GPU, `--decode-graphs`), **Qwen4-35B-A3B**, **Qwen3.8-Flash-Next**, **Hy4-Flash**, **Muse-Glimmer 1.5 30B**, **Ling-3.2-Air**, and **Inkling 2 Mini**.
- **Hakua Desktop Hub & GPU routing**: Integrated desktop Hub downloads, aligned GPU identity and parallel serving, and optional Julietta draft support.
- **Camera capture**: The camera dialog waits for the first video frame before enabling **Capture**, resets cleanly on **Flip camera**, and attaches the photo as a JPEG.
- **API context windows**: Direct OpenAI and Claude connections use each model's context window for chat history, meters, and agent routing, allowing more than 40 messages when they fit.
- **Windows fixes**: Fresh sampling seeds on Windows, upstream engine exit diagnostics, and cleaner Inkling harness slot-log collection.

## Windows downloads

| File | Size | SHA-256 | How to start |
| --- | --- | --- | --- |
| `Strata-All-in-One-v0.14.2-windows-x64-cuda135.zip` | 978.3 MiB | `601925223334a7db6ce24a33a19c0a92d021231a17fb34a7cf58c2fd261d5a57` | Extract to a short local path, close Strata, and run `Start-Strata.cmd`. |
| `Strata-0.14.2-windows-x64-setup.exe` | 124.2 MiB | `a0c81ba1af6268c5b2aad408adebd229182563e3be21574131c9df5419f1712e` | Run the per-user installer, then open **Strata**. |
| `Strata-0.14.2-windows-x64-portable.zip` | 214.1 MiB | `f30f436c2ddcda5d1f6752e6c9fd017933371b5601cca2f6aab64ef89cfc063f` | Extract to a new local folder and run `Strata\strata-desktop.exe`. |
| `SHA256SUMS` | — | — | Verify each download before opening it. |

The standalone installer and portable ZIP do not bundle the GPU engine: use **Settings → Update engine** to install the engine for your GPU. The All-in-One ZIP bundles both CUDA 13.5 engines (`flash_next` + `q4_lite`) and CUDA 13.5 runtime DLLs (`cudart64_13.dll`, `cublas64_13.dll`, `cublasLt64_13.dll`). These manual builds are unsigned; back up settings and chats before updating. Install GPU drivers and download model weights separately.

## Verification

- Desktop per-user NSIS install + `--self-test`: **13/13 steps passed** (`strata-desktop.exe` v0.14.2, `strata-control` 0.14.2, Host 0.14.2).
- `flash_next` CUDA 13.5 component (`strata-engine` 0.14.2): `package_engine.py --verify`, `verifyEngine`, `verifyNativeBuild`, `checkLane`, `probeUnified` (14 families), `check_no_mmq.py` (bytes CLEAN) all passed; manifest SHA-256 `73902bf8bd1f15d42bd33f76106461088ec6ac37d2c2066f9cadfe1c55934d65`.
- `q4_lite` CUDA 13.5 component (`strata-q4-lite` 0.14.2): `package_engine.py --verify`, `verifyEngine`, `verifyNativeBuild`, `checkLane`, `probeUnified` (15 families) all passed; manifest SHA-256 `781cb7ff5b85af6576a13013f03c08c6296114217369b5c17c949d018cfa24f5`.
- All-in-One ZIP assembled and verified via `tools/packaging/all_in_one_release.ps1` + `tools/release/manual_windows_gate.py --build-all-in-one`.

## Ubuntu 24.04

Ubuntu packages are not included in this release. Build them on Ubuntu 24.04 with `tools/release/build_ubuntu.py`.
