# Hakua Cleanroom MIT Total-O(1) Hierarchical KV-Cache (C++20 + Julietta + CUDA 13.5)

100% cleanroom MIT implementation of a strict Total-$O(1)$ hierarchical KV-cache architecture with:
- **Zero-allocation fixed-budget storage (`Δ0 B` host & VRAM growth)** across Tier-0 (Attention Sinks + Active Sliding Window), Tier-M ($4\times$ coarsened prototypes), Tier-L ($16\times$ coarsened prototypes), and Tier-D (bounded $N_D = 256$ W-TinyLFU anchor store with periodic halving, revision, revocation, and Dual Abstention Gate).
- **FP64 Cody-Waite RoPE** (CPU C++20 & CUDA 13.5) eliminating FP32 phase collapse at $500\text{M}$-token horizons ($32/32$ unique phases).
- **Phase-Aligned Prototype Merging + $\log m_r$ Mass Correction** preserving attention softmax denominator balance across coarsened tiers.
- **Julietta Speculative Bridge** (`JuliettaO1Bridge`) synchronizing Julietta's 3-gram tail & orthogonal Cayley-RoPE with in-place GPU KV epoch rebases (`Δ0 B` VRAM).

## Build & Run (Windows, CUDA 13.5 + MSVC C++20)

```cmd
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
nvcc -std=c++20 -O2 -gencode arch=compute_86,code=sm_86 -gencode arch=compute_120,code=sm_120 ^
  tools\hierarchical_o1_kv\hakua_o1_kv_cuda.cu -o hakua_o1_kv_test.exe
hakua_o1_kv_test.exe
```
