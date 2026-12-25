# Hakua / Strata v0.15.0 — Windows x64 release (with CUDA 13.5 All-in-One)

Hakua / Strata v0.15.0 introduces the **Cleanroom Oracle Reference Suite** (`tools/oracle/` across Python, C11, C++20, and CUDA 13.5 Tensor Core with cross-quant / mixed-quant tokenizer-matched verification), wires the **DSV4.1 BF16 / Q8_0 Engram bridge** for **Muse-Glimmer 1.5 30B**, **GLM-5.4**, and **Qwen4** plus **Grammar MoE** routing into both **GUI** and **CLI**, and fixes UI localization, update feed 404 fallback, NSIS fresh silent-install, and Windows engine build issues.

## Highlights

- **Cleanroom Oracle Reference Suite (`tools/oracle/`)**: Reference implementations covering upstream + Hakua catalogs (GSO/RSQ, DFlash2, MTP, QSA, DSA, Loop/Layer-Repeat, FlashAttention-4, CHiPS, Q4-Lite, GLM-5.4, Muse-Glimmer, Inkling 2, NemoChonk) in Python, C11, C++20, and CUDA 13.5 + Tensor Core (`sm_86` RTX 3080 / `sm_120` RTX 5060 Ti verified), plus cross-quant / mixed-quant tokenizer-matched verification.
- **DSV4.1 BF16 / Q8_0 Engram Bridge (GUI & CLI)**: Wired `tools/ds4_to_qwen4_engram/` conversion circuit into `terminal/strata_control/engram_bridge.py`, GUI Advanced Settings (`adv.engramBridge`, `adv.engramCorr`, `adv.dsv41Shard3`), and CLI (`--engram-bridge bf16|q8`, `--engram-corr`, `--dsv41-shard3`) for **Muse-Glimmer 1.5 30B**, **GLM-5.4**, and **Qwen4** (`q4_lite`).
- **Grammar MoE Routing (GUI & CLI)**: Added `terminal/serve/grammar_moe.py` and wired `--grammar-moe` / `--grammar-moe-experts` (`json`, `code`, `math`, `tool`, or custom `name=path.gbnf`) into both GUI and CLI.
- **Cleanroom O(1) Fast-Weight KV-Cache & Fail-Closed SPILL (All 15 Engines, MIT)**: Added `engine/include/strata/core/fast_weight_kv.hpp`, `engine/src/core/fast_weight_kv.cpp`, `engine/include/strata/kernels/fast_weight_kv.cuh`, `engine/src/kernels/cuda/fast_weight_kv.cu`, and GUI/CLI wiring (`--fast-weight-kv`, `--fast-weight-kv-mib`, `--fast-weight-anchors`, `--no-fast-weight-spill`, `--fast-weight-kv-selftest`) across all unified & standalone engines.
- **Unified CUDA 13.5 engines (`flash_next` & `q4_lite`, `sm_86` + `sm_120`)**: Both unified `strata.exe` geometries built at v0.15.0 and bundled in the Windows All-in-One ZIP covering all 15 supported model families.
- **Bug fixes & Playwright E2E regression**:
  - Fixed `"の の RAM + VRAM"` duplicate particle in `VersionPicker.tsx` and `"Downloading the model 個のファイル"` in `i18n.ts` / `gtui-*.json` (all 10 locales).
  - Added automatic HTTP 404 fallback in `terminal/strata_control/feed.py` to upstream signed `strata-feed.json` (Ed25519 signature verification preserved).
  - Fixed NSIS `/S` fresh install exit code 2 in `app/desktop/src-tauri/nsis/installer.nsi`.
  - Fixed Defender first-scan timeout and duplicate MSVC `/LINKREPRO` libs in `tools/build_hakua_engine.mjs`, and non-English locale timeout in `app/host/tests/browser/camera-capture.mjs`.

## Windows downloads

| File | Size | SHA-256 | How to start |
| --- | --- | --- | --- |
| `Strata-All-in-One-v0.15.0-windows-x64-cuda135.zip` | 978.3 MiB | `b7c570059e9a8cbd859d97865d0472be19033f1406a8b12f1ea88aa247b22637` | Extract to a short local path, close Strata, and run `Start-Strata.cmd`. |
| `Strata-0.15.0-windows-x64-setup.exe` | 124.2 MiB | `ca0fae3b16ca72561d438b95338454522989f28ca6cd36756e822973f27a053b` | Run the per-user installer, then open **Strata**. |
| `Strata-0.15.0-windows-x64-portable.zip` | 214.1 MiB | `45f3aba95d69768d819ed78d82a5cc66152461109f259ba38cee6a6929c23ccd` | Extract to a new local folder and run `Strata\strata-desktop.exe`. |
| `SHA256SUMS` | — | — | Verify each download before opening it. |

The standalone installer and portable ZIP do not bundle the GPU engine: use **Settings → Update engine** to install the engine for your GPU. The All-in-One ZIP bundles both CUDA 13.5 engines (`flash_next` + `q4_lite`) and CUDA 13.5 runtime DLLs (`cudart64_13.dll`, `cublas64_13.dll`, `cublasLt64_13.dll`). These manual builds are unsigned; back up settings and chats before updating. Install GPU drivers and download model weights separately.

## Verification

- Unit & oracle suites: `terminal/tests/test_engram_bridge_and_grammar_moe.py` + `tools/oracle/test_oracle.py` (16/16 passed), `tests/build-hakua-engine.test.mjs` (4/4 passed), C11 / C++20 / CUDA 13.5 Tensor Core oracle tests passed on RTX 3080 (`sm_86`) and RTX 5060 Ti (`sm_120`).
- Playwright E2E: `camera-capture.mjs`, `hakua-nav-regression.mjs`, and `pw-real-e2e.mjs` (all 5 routes, 0 page errors) passed.
- Desktop per-user NSIS install + `--self-test`: **PASS** (`strata-desktop.exe` v0.15.0, `strata-control` 0.15.0, Host 0.15.0, exit 0).
- `flash_next` CUDA 13.5 component (`strata-engine` 0.15.0): `package_engine.py --verify`, `verifyEngine`, `verifyNativeBuild`, `checkLane`, `probeUnified` (14 families), `check_no_mmq.py` (bytes CLEAN), and live GPU `--fast-weight-kv-selftest` (`diff_reuse=4`, `decision=serve_o1`, `max_cuda_w_diff=7.451e-09`) all passed; manifest SHA-256 `5fadef2476581ff2e9fce186506c346c904436c51eaa34775e5f9bc43605da80`.
- `q4_lite` CUDA 13.5 component (`strata-q4-lite` 0.15.0): `package_engine.py --verify`, `verifyEngine`, `verifyNativeBuild`, `checkLane`, `probeUnified` (15 families), and live GPU `--fast-weight-kv-selftest` (`diff_reuse=4`, `decision=serve_o1`, `max_cuda_w_diff=7.451e-09`) all passed; manifest SHA-256 `28945dba51b15ec436e9ccf53b5b51395a42096009c5327270ed887fcba585dd`.
- All-in-One ZIP assembled and verified via `tools/packaging/all_in_one_release.ps1` (978.3 MiB, SHA-256 `b7c570059e9a8cbd859d97865d0472be19033f1406a8b12f1ea88aa247b22637`).

## Ubuntu 24.04

Ubuntu packages are not included in this release. Build them on Ubuntu 24.04 with `tools/release/build_ubuntu.py`.
