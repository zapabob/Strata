# Hakua GPU-Resident Persistent Soft-MCU Controller (C++20 + CUDA 13.5, MIT)

Cleanroom MIT implementation of a **1-SM GPU-Resident Persistent Soft-MCU** that eliminates Windows WDDM per-token GPU↔CPU round-trips by keeping the entire decode control plane on-GPU:
- **Grammar MoE / GBNF GPU Warp Bitmask FSM**
- **On-GPU Masked Argmax / Sampling**
- **On-GPU Speculative Draft Verification (MTP / DFlash-2) + EOS Stop Check**
- **On-GPU O(1) KV Epoch Rebase Trigger + Lock-Free Atomic Doorbell (`__nanosleep`)**

## Build & Benchmark (CUDA 13.5 + MSVC C++20)

```cmd
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
nvcc -std=c++20 -O2 -gencode arch=compute_86,code=sm_86 -gencode arch=compute_120,code=sm_120 ^
  tools\gpu_mcu\hakua_gpu_mcu.cu -o hakua_gpu_mcu_bench.exe
hakua_gpu_mcu_bench.exe
```
