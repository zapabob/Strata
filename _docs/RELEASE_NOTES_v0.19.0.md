# Release Notes — Hakua / Strata v0.19.0

- Date: 2026-12-29
- Platform: Windows x64 + CUDA 13.5 (`sm_86`, `sm_120`)
- Highlight: **Muse-Glimmer 2-GPU Windows WDDM Pseudo-P2P & Pseudo-SLI Asymmetric FFN TP2 (up to 216.71 tok/s on RTX 3080 10 GB + RTX 5060 Ti 16 GB)**

## Key Changes

1. **Windows WDDM Pseudo-GPU P2P (`engine/src/glimmer/glimmer_pseudo_p2p.{hpp,cu}`)**:
   - Portable mapped zero-copy pinned host channel (`cudaHostAllocMapped | cudaHostAllocPortable`) shared directly across GPU 0 and GPU 1 over PCIe.
   - System-scope acquire/release atomics (`st.release.sys.global.u32` / `ld.acquire.sys.global.u32` + `__threadfence_system()` + `__nanosleep(64)` with bounded spin guards).
   - Captured directly inside per-device CUDA Graphs (`graph_dev0` + `graph_dev1`) with immediate WDDM `cudaStreamQuery` flushes.
   - Supports BF16 compression (default, 50% PCIe bytes) and FP32 bit-exact mode (`GLIMMER_PSEUDO_P2P_FP32=1`).
2. **Pseudo-SLI Asymmetric FFN TP2 (`engine/src/glimmer/glimmer_model.hpp`, `glimmer_engine.cu`)**:
   - Shards all 52 layers' 78 FFN superblocks (256-neuron aligned) asymmetrically across both GPUs in proportion to effective bandwidth (e.g. 52/78 on RTX 3080 + 26/78 on RTX 5060 Ti).
   - Single-CTA fused `Q8_1` activation broadcast (`k_fused_q8_send` / `k_fused_q8_recv`) cuts PCIe bytes by 44% vs BF16 and eliminates 52 peer quantization kernels/round.
   - Single-CTA fused BF16 reduce (`k_fused_reduce_send_bf16` / `k_fused_reduce_recv_add_bf16`) eliminates inter-kernel launch gaps.
3. **2-GPU Planner & Heterogeneous Feature Fixes (`engine/src/glimmer/glimmer_planner.hpp`, `glimmer_engine.cu`)**:
   - Keeps DFlash-2 selector on GPU when combined 2-GPU VRAM exceeds 16.5 GiB (fixes ~232 ms/round CPU stall).
   - Bandwidth-aware, VRAM-clamped dual-GPU layer cut (`cudaDevAttrMemoryClockRate` × `GlobalMemoryBusWidth`).
   - Per-device heterogeneous feature detection (`sm_86` tiled + `sm_120` NVFP4/FP8 prefill simultaneously).
   - Separated `glimmer_pseudo_p2p.cu` and removed Release `-lineinfo` in `engine/src/glimmer/CMakeLists.txt` to resolve CUDA 13.5 `ptxas` DWARF abbrev overflow.

## Real-Hardware Verification (RTX 3080 10 GB + RTX 5060 Ti 16 GB)

Model: `Muse-Glimmer-1.5-30B-CHiPS-Abliterated-UD-IQ4_XS.gguf` + `dflash-Muse-Glimmer-1.5-30B-Q4_K.gguf` (`--gpus 2 --ctx 8192 --kv q8_0 --temp 0`, 256 generated tokens):

- **Code generation (`prompt_chat_code.csv`, `draft-k=7`)**: `13.92 tok/s` (default 0.15.0) → `56.13 tok/s` (0.18.0 manual flags) → **`59.41 tok/s`** (`avg_target`: `46.77ms → 38.81ms`, `pp`: `431.6ms → 226.3ms`)
- **Class refactoring (`prompt_refactor.csv`, `draft-k=15, muse`)**: `102.88 tok/s` (PP Graphs) → **`126.61 tok/s`**
- **Coding-agent edit (`prompt_edit_py.csv`, `draft-k=15, muse`)**: **`171.48–216.71 tok/s`** (BF16, `avg_target`: `88.8ms → 73.8ms`, `pp`: `1032–1294ms → 736–908ms`), **`202.09 tok/s`** in FP32 bit-exact mode (**256/256 greedy tokens 100% bit-exact vs 0.18.0 baseline**)
- **Unit tests**: `glimmer_protocol_tests` PASS, `glimmer_continuation_tests` PASS
- **Cleanroom**: `check_no_ggml.py --sources` = 0 problems
