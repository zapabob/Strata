# Hakua / Strata v0.16.0 Release Notes

## Highlights
- **Full 3-Way Upstream Sync (`Niko1221/Strata` v0.2.44 / engine 0.1.96, `464a7bde8`)**:
  - Native **Hy4.1-Flash GGUF** 4-vendor engine (CUDA / HIP / Metal / SYCL) with DFly2.1 + Vision companions, 30×512 SWA ring KV, 4K–1M context, `--parallel`, and `hy_v4_flash` alias.
  - **NemoChonk GSQ-RCO** CUDA Stage 1 & 2 optimizations, P08 `context_memory` diagnostics, and TUI/CLI download fixes.
  - All Hakua fork features preserved and aligned to upstream APIs (DeepSeek-V4.1-Flash 1017/1214, Meta Glimmer / Muse-Glimmer, GLM-5.4, Qwen3.8-Dense, Activation Steering, Fast-Weight KV, Grammar MoE, CUDA 13.5 CCCL build support).
- **DSV4.1 Engram (N-gram) End-to-End GUI & CLI Wiring**:
  - Connected `DeepSeek-V4.1-Flash-1214-engram-Q8_0.gguf_file` & BF16 Engram bridge into **GLM-5.4 (`strata-glm54`)**, **Meta Glimmer / Muse-Glimmer (`strata-glimmer`)**, and **Qwen4** across C++ runners, GUI (`NativeSettings`), and CLI (`--engram-dtype`, `--dsv41-shard3` / `--ngram-table`, `--engram-corr`).
- **O(1) Search + Prefill-Hidden Engram Read Overlap (`engine/include/strata/core/o1_prefill_engram.hpp`)**:
  - 4-way set-associative strict O(1) bounded row cache + persistent zero-spawn worker thread + non-blocking CUDA H2D stream hiding Engram read latency behind Layer 0 Prefill GEMMs (**100.0% hidden, 0 µs exposed wait, 512/512 warm O(1) hits, bit-exact** on both RTX 3080 & RTX 5060 Ti).
- **Cleanroom MIT CUDA 13.5 / C++20 Engineering Suite (`tools/`)**:
  - `tools/sm86_fp4_compat/`: Software MXFP4 (E8M0, b32) & NVFP4 (E4M3, b16) inference layer for RTX 3080 (`sm_86`) — **201.5 GB/s MXFP4**, **279.1 GB/s NVFP4** Decode GEMV, **69.9 TFLOPS** NVFP4→FP16-accum TC Prefill.
  - `tools/hierarchical_o1_kv/`: Strict Total-O(1) Hierarchical KV-Cache (Tier-0/M/L/D, W-TinyLFU, Dual Abstention, FP64 Cody-Waite RoPE, Julietta Cayley-RoPE).
  - `tools/gpu_mcu/`: 1-SM GPU-Resident Persistent Soft-MCU (6.92× faster on RTX 3080, 8.09× on RTX 5060 Ti).
  - `tools/rtx3080_sm86_unlock/`: Sanctioned RTX 3080 (`sm_86`) FP16-accum 2× TC (**105.8 TFLOPS**) + L2 Persistence Window (**1472.7 GB/s**).
  - Revised **Oracle GGUF / C11 / C++20 / CUDA 13.5** reference suite (`tools/oracle/`): MXFP4/NVFP4 `sm86_fp4_compat_needed`, `engram_bridge_eligible`, `o1_prefill_engram_plan`, `is_engram_q8_standalone`.

## Release Assets (Windows x64 + CUDA 13.5)
- `Strata-All-in-One-v0.16.0-windows-x64-cuda135.zip` (pending build SHA-256)
- `Strata_0.16.0_x64-setup.exe` (pending build SHA-256)
- `Strata-0.16.0-windows-x64-portable.zip` (pending build SHA-256)
- `SHA256SUMS`
