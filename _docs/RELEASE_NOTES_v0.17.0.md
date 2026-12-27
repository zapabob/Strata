# Hakua / Strata v0.17.0 Release Notes

## Highlights
- **4-Token Strided Closed-Form Hyperbolic Interpolation + HorizonKV `SBOX-8` Sparse O(1) KV + `SalienceNeedleVault`**:
  - **Closed-Form 4-Token Strided Hyperbolic Interpolation (`Z_4` / `M_4`)**: Encodes every 4-token canonical phase-0 tile at offsets `u = (-1.5, -0.5, +0.5, +1.5)` into centroid + least-squares slope `(\mu_K, \Delta_K, \mu_V, \Delta_V)`, reducing intra-tile attention reconstruction error from `2.17e-02` (naive centroid) to **`4.41e-10`** (**4.9×10⁷× lower error**).
  - **4-Way Set-Associative `SalienceNeedleVault`**: Pins high-salience mid-context exact facts (numbers, identifiers, UUIDs, variable names) verbatim in strict O(1) without interpolation blur when evicted from the Recent Window, with unified `revoke()` and range tombstoning.
  - **Cleanroom MIT HorizonKV (`ashhart/HKV`, MIT License) `QBox × KBox` (`SBOX-8`) Sparse O(1) Recall + Bounded Host-RAM INT8 Cold Ring**: IEEE-754-sound sign-split interval upper bound (`q^+ @ k_hi^T + q^- @ k_lo^T + Higham margin`) + Level-2 `SBOX-8` super-box pruning + Dual-Channel (`UB ∪ Midpoint`) fixed-budget selection + `ri=16` staggered refresh + `</think>` draft tombstoning.
  - Wired across C++20 (`tools/hierarchical_o1_kv/hakua_o1_kv.hpp`), CUDA 13.5 (`hakua_o1_kv_cuda.cu`), Strata runtime O(1) KV policy (`engine/include/strata/core/o1_kv_budget.hpp`), and FP64 Python Oracle (`tools/oracle/hierarchical_o1_kv_ref.py`).
  - Verified `ALL PASS` across both **RTX 3080 (`sm_86`, 10.0 GiB)** and **RTX 5060 Ti (`sm_120`, 15.9 GiB)** (`delta_bytes = 0`, `vram_delta = 0 B` across 3× GPU KV epoch rebases, `32/32` unique FP64 Cody-Waite RoPE phases at 500M horizon, `cpu_vs_cuda135_diff = 3.492e-10`).
- **Carried Forward from v0.16.0**:
  - Full 3-way upstream sync (`Niko1221/Strata` v0.2.44 / engine 0.1.96: 4-vendor native **Hy4.1-Flash GGUF**, **NemoChonk GSQ-RCO** CUDA Stage 1 & 2).
  - **DSV4.1 Engram (N-gram)** GUI & CLI end-to-end wiring for GLM-5.4, Meta Glimmer / Muse-Glimmer, and Qwen4 + **O(1) Prefill-Hidden Engram Read Overlap** (`100.0%` hidden, `0 µs` exposed wait).
  - RTX 3080 (`sm_86`) Software **MXFP4 / NVFP4** inference layer (`201.5 / 279.1 GB/s` Decode GEMV, `69.9 TFLOPS` Prefill) and 1-SM **GPU Soft-MCU** (`6.92×–8.09×` faster).

## Release Assets (Windows x64 + CUDA 13.5)

| File | Size | SHA-256 |
| --- | --- | --- |
| `Strata-All-in-One-v0.17.0-windows-x64-cuda135.zip` | TBD (verified post-packaging) | `TBD` |
| `Strata-0.17.0-windows-x64-setup.exe` | TBD (verified post-packaging) | `TBD` |
| `Strata-0.17.0-windows-x64-portable.zip` | TBD (verified post-packaging) | `TBD` |
| `SHA256SUMS` (digest of the file itself) | TBD | `TBD` |

Ubuntu packages are not included in this release; the four Ubuntu asset names stay declared but unqualified in `docs/data/release.json` (`additional_assets_qualified: false`).
