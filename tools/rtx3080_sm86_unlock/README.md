# RTX 3080 (`sm_86`) C++20 + CUDA 13.5 Sanctioned Performance Unlock Suite (MIT)

Cleanroom MIT benchmark and reference module demonstrating the 4 sanctioned CUDA 13.5 / C++20 performance unlocks on GeForce RTX 3080 (Ampere `sm_86`):
1. **FP16-Accumulate 2× Tensor Core (`CUBLAS_COMPUTE_16F` vs `CUBLAS_COMPUTE_32F`)**
2. **L2 Cache Persistence Window (`cudaAccessPolicyWindow` on RTX 3080's 5 MiB L2)**
3. **Ampere `cp.async.cg.shared.global` Double-Buffered Async DMA Pipeline**
4. **1-SM Persistent Soft-MCU** (companion in `tools/gpu_mcu/hakua_gpu_mcu.cu`)

## Build & Run (Windows, CUDA 13.5 + MSVC C++20)

```cmd
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
nvcc -std=c++20 -O2 -gencode arch=compute_86,code=sm_86 tools\rtx3080_sm86_unlock\rtx3080_unlock.cu -lcublas -o rtx3080_unlock.exe
set CUDA_DEVICE_ORDER=PCI_BUS_ID
set CUDA_VISIBLE_DEVICES=0
rtx3080_unlock.exe
```
