# Hakua Cleanroom MIT Software MXFP4 & NVFP4 Compatibility Layer (`sm_86` RTX 3080)

RTX 3080 (Ampere `sm_86`) lacks Blackwell's hardware `FP4` Tensor Core instructions (`mma.sync...e2m1`), so natively quantized **MXFP4** (OCP E8M0 block-32) and **NVFP4** (NVIDIA FP8 E4M3 block-16 + global FP32 scale) weights cannot execute via hardware FP4 MMA.

This Cleanroom MIT C++20 + CUDA 13.5 layer enables **full MXFP4 & NVFP4 inference on RTX 3080 (`sm_86`)** with zero extra model VRAM:

- **Decode GEMV (`k_mxfp4_gemv_sm86` / `k_nvfp4_gemv_sm86`)**: Split-tensor aligned `uint4`/`uint2` weight loads + `float4` activation loads + branchless register-only `E2M1 -> FP32` decode (zero constant-cache serialization) + warp shuffle reduction.
- **Prefill GEMM (`k_nvfp4_dequant_to_fp16` + cuBLAS `CUBLAS_COMPUTE_16F`)**: Vectorized on-the-fly NVFP4 -> FP16 dequant feeding RTX 3080's 105+ TFLOPS FP16-accum Tensor Cores.

## Real-Hardware Benchmark (CUDA 13.5, `nvcc -std=c++20 -O3`)

| GPU | Workload (`8192×4096`) | Max Abs Error vs FP64 CPU | Real Throughput |
|---|---|---:|---:|
| **RTX 3080 (`sm_86`, 68 SMs, 350W)** | MXFP4 (E8M0, b32) Decode GEMV | `7.535e-06` | **201.5 GB/s** (`4.42 ms / 50`) |
| **RTX 3080 (`sm_86`, 68 SMs, 350W)** | NVFP4 (E4M3, b16) Decode GEMV | `6.409e-06` | **279.1 GB/s** (`3.38 ms / 50`) |
| **RTX 3080 (`sm_86`, 68 SMs, 350W)** | NVFP4 -> FP16-Accum TC Prefill (`T=512`, incl. dequant) | — | **69.9 TFLOPS** (`9.83 ms / 20`) |
| **RTX 5060 Ti (`sm_120`, 36 SMs)** | MXFP4 / NVFP4 Decode GEMV (compat check) | `7.535e-06` / `6.409e-06` | **193.2 / 234.9 GB/s** |

## Build & Run

```powershell
nvcc -std=c++20 -O3 -Xcompiler /wd4819 `
  -gencode arch=compute_86,code=sm_86 -gencode arch=compute_120,code=sm_120 `
  -I tools/sm86_fp4_compat tools/sm86_fp4_compat/test_sm86_fp4.cu -lcublas -o test_sm86_fp4.exe
.\test_sm86_fp4.exe 0
```
