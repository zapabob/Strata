# Hakua / Strata v0.15.1 — Windows x64 release (with CUDA 13.5 All-in-One)

Hakua / Strata v0.15.1 fixes asymmetric multi-GPU VRAM OOM crashes across all device-0-primary engines, completes end-to-end GUI & CLI wiring for **Unsloth `DeepSeek-V4.1-Flash-1214-engram-Q8_0.gguf_file`**, **Grammar MoE**, and **Cleanroom O(1) Fast-Weight KV-Cache**, and hardens Windows parallel downloads against pipe `EINVAL` crashes.

## Highlights

- **All-Engine Asymmetric Multi-GPU Stability Fix**: Updated `terminal/serve/server.py` (`ordered_gpus`) to automatically place the largest-VRAM GPU first (logical device 0) for **Muse-Glimmer**, **DeepSeek-V4.1**, **Qwen4**, **GLM-5.4**, and **Universal**, while preserving Main-last ordering for **Flash-Next** and explicit `--layer-split`/`--peer-device` layouts.
- **Unsloth `DeepSeek-V4.1-Flash-1214-engram-Q8_0.gguf_file` End-to-End Wiring (Muse-Glimmer & Qwen4)**: Verified byte-exact offset match (`L1@192`, `L14@104449677888`, `208,902,215,392` B) with `NvmeQ8RowCache`, added `.gguf_file` auto-discovery in `dsv41_family.py` / `engram_bridge.py`, and wired CLI/C++ handling in `q4_main.cpp` and `muse_glimmer_main.cpp`.
- **Full GUI & CLI End-to-End Wiring**: Added `dsv41_engram_dtype`, `dsv41_shard3`, `dsv41_engram_corr`, `grammar_moe`, `grammar_moe_experts`, `fast_weight_kv`, `fast_weight_kv_mib`, and `fast_weight_anchors` to Desktop GUI `NATIVE_FIELDS` / `APP_OWNED_FIELDS` and CLI `strata launch` (`settings.py`, `cmd.py`, `runner.py`).
- **Drafting & Download Reliability Fixes**: Fixed `muse_kind.py` to strip `--draft` when `drafting == "off"`, and added `_JSONL_LOCK` + `OSError` guard in `terminal/setup.py:event()` to eliminate Windows `OSError: [Errno 22] Invalid argument` download crashes.

## Windows downloads

| File | Size | SHA-256 | How to start |
| --- | --- | --- | --- |
| `Strata-All-in-One-v0.15.1-windows-x64-cuda135.zip` | _TBD_ | _TBD_ | Extract to a short local path, close Strata, and run `Start-Strata.cmd`. |
| `Strata-0.15.1-windows-x64-setup.exe` | _TBD_ | _TBD_ | Run the per-user installer, then open **Strata**. |
| `Strata-0.15.1-windows-x64-portable.zip` | _TBD_ | _TBD_ | Extract to a new local folder and run `Strata\strata-desktop.exe`. |
| `SHA256SUMS` | — | — | Verify each download before opening it. |

The standalone installer and portable ZIP do not bundle the GPU engine: use **Settings → Update engine** to install the engine for your GPU. The All-in-One ZIP bundles both CUDA 13.5 engines (`flash_next` + `q4_lite`) and CUDA 13.5 runtime DLLs (`cudart64_13.dll`, `cublas64_13.dll`, `cublasLt64_13.dll`). These manual builds are unsigned; back up settings and chats before updating. Install GPU drivers and download model weights separately.

## Verification

- Unit & oracle suites: 20/20 passed (`test_engram_bridge_and_grammar_moe.py`, `test_fast_weight_kv.py`, `tools/oracle/test_oracle.py`); all-engine `ordered_gpus` matrix verified (`ALL_ENGINES_GPU_ORDER_VERIFY=PASS`).
- Desktop per-user NSIS install + `--self-test`: _TBD_.
- CUDA 13.5 engines (`flash_next` & `q4_lite`) + All-in-One ZIP: _TBD_.

## Ubuntu 24.04

Ubuntu packages are not included in this release. Build them on Ubuntu 24.04 with `tools/release/build_ubuntu.py`.
