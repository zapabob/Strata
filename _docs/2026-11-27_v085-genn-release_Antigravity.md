# Hakua v0.8.5 (Gen-N) Implementation & Release Log

- **Date**: 2026-11-27
- **Implementer**: Antigravity (Swarm: `@nvfp4-opt`, `@cpu-simd-opt`, `@bench-verifier`, `@release-ops`)
- **Target Hardware**: AMD Ryzen 5 4500 (6C/12T AVX2+FMA+F16C, 8 MB L3), 32 GiB RAM, NVIDIA RTX 5060 Ti 16 GiB (Blackwell SM120a, CUDA 13.5.37)
- **Version Unification**: Product `0.8.5`, Engine `0.8.5`, Control `0.6.3` (`releaseQualified=false`, unsigned local build)

## 1. Engineering Changes Summary
- **CPU AVX2+FMA & Lightweight Pool (`@cpu-simd-opt`, 100% bit-exact)**:
  - `engine/include/strata/kernels/cpu/pool.hpp` & `engine/src/kernels/cpu/pool.cpp`: per-worker `alignas(64) WorkerPark wparked_[i]` (zero locked-RMW wake/park contention), lazy Q2_0 `split_multi_q2_` + lazy `split_` + lazy-grow `split_multi_` from 16 slots (**-13.9 MiB RAM** upfront, decode stride 160 KiB -> 96 KiB), hoisted `now_ms()` out of host `drain()`.
  - `engine/src/kernels/cpu/nvfp4_avx2.cpp`: zero-spill 4-row unrolled `row_dot4_t1` (`<=13/16` YMM) + 2-line `_MM_HINT_NTA` & deduplicated block prefetch.
  - `engine/src/kernels/cpu/kq_avx2.cpp`: single-constant `hi_bits_16` + 2-line `_MM_HINT_NTA` prefetch in `kq256_down_t1_q5_0` & `kq256_down_t1_q8_0`.
- **RH-True Mathematical Science, SM120 Fusion & Lightweight DMA (`@nvfp4-opt`)**:
  - `engine/include/strata/math/riemann_rh.hpp` & `scripts/shinka_evolve_genn.py` (+ `scripts/shinka_evolve_genn_best.json`): Odlyzko 8-zero RH explicit-formula spectral phase (`rh_explicit_spectral_phase`, `rh_spectral_entropy_decay`) + RH-UCB cold-start admission bound (`rh_ucb_admission_bonus`) combined with real-machine-optimal Zeta/LeCaR/von-Koch constants.
  - `engine/src/inkling2/inkling2_kernels.cuh` & `engine/src/inkling2/inkling2_engine.cu`: 100% bit-exact fused `k_combine_shortconv_t1` and `k_combine_hybrid_shortconv_t1` (-48 kernel launches & -48 `moe_raw` HBM round-trips/tok across all 48 layers); reused single `dma_pin[2]` double-buffer across layers in `place_experts` (load time -31% to -41%); tuned Windows pinned-RAM headroom (`head_b = 4096 MiB`, safely above 3 GiB floor) -> `SSD_mmap = 0` across all 4 modes.

## 2. Real-Machine Verification (`@bench-verifier`, #56)
`Sakura-Inkling-2-Mini-Uncensored-Q4_K_M.gguf` (98K, `--kv-q8 --bench --chunk 512 --tokens 1..16 --max-new 32`):

| Mode (`VRAM`) | Load (s) | GPU / RAM / SSD | Hits / Misses | pp (t/s) | tg (t/s) | cpu_ms | Parity vs v0.8.3 ref | Delta vs v0.8.4 / v0.8.3 |
|---|---:|---|---:|---:|---:|---:|---|---|
| **Default `11.5 GiB`** | 124.95 | 2329 / 743 / **0** | 7416 / 1704 | 36.75 (435.4ms) | 17.09 (1813.5ms) | 940.1 | **32/32 exact** | vs v0.8.3: **pp +58.3%, tg +8.0%, cpu_ms -21.4%** |
| **Default `8.5 GiB`** | 73.41 | 1735 / 1337 / **0** | 5827 / 3293 | **24.35** (657.0ms) | 10.14 (3056.9ms) | **2045.4** | coherent | vs v0.8.4: **cpu_ms -5.4%, pp +3.0%**; vs v0.8.3: **tg +67.3%, cpu_ms -47.0%** |
| **`--transcode-q6k-nvfp4` `11.5 GiB`** | **98.58** (-41%) | **2618** / 454 / **0** | **8109** / 1011 | **60.01** (266.6ms) | **26.11** (1187.4ms) | **462.0** | **32/32 exact** | vs v0.8.4: **tg +29.8%, cpu_ms -44.2%, load 1.70x**; vs v0.8.3: **tg +65.0%** |
| **`--transcode-down-nvfp4` `11.5 GiB`** | **68.33** (-31%) | **2725** / 347 / **0** | **8414** / 706 | **44.02** (363.5ms) | **26.59** (1165.8ms) | **288.4** | 29/32 exact | vs v0.8.4: **tg +34.8%, cpu_ms -59.8%, load 1.45x**; vs v0.8.3: **tg +68.1%, cpu_ms -75.9%** |

## 3. Packaging & Release Evidence (`@release-ops`)
- **Version bumps (`0.8.4` -> `0.8.5`)**: `VERSION`, `app/host/package.json`, `app/desktop/package.json`, `app/desktop/src-tauri/Cargo.toml` (+ `Cargo.lock`), `docs/data/release.json`, `engine/CMakeLists.txt`.
- **Frozen native source snapshot**: `H:\Strata\build\native-source-085`, commit `1c2e93e738b848bdff4402dc866504d355bb1c01` (`buildId=1c2e93e738b8`).
- **Engine component (`0.8.5-windows-x86_64-cuda-cuda13`)**:
  - Manifest SHA-256: `05b6defc005b8afd28f3e53439212ba406ef52eb5f6c8855b1a77512dbd6a1b2`
  - `strata.exe` (`strata 0.8.5`): `4fbcb8fcf9207ef3bdc69fb1ffeb1f9dd732277c5b3fe18463f1f5bb5849f010`
- **Release gate (`verify-release.mjs`)**: PASSED twice (`Release payload verified: Hakua 0.8.5, engine 0.8.5, Control 0.6.3`), UI built with Node `24.22.3` + `STRATA_PUBLIC_PACKAGE=1`.
- **NSIS installer**: `H:\Strata\releases\Strata-0.8.5-windows-x64-setup.exe` (`127,405,377` bytes, SHA-256 `da0ee28dd4a8cea1c1125a705ffd323516a3b6269e84c8b3e86adb51f8f899f7`), `H:\Strata\releases\SHA256SUMS-v085.txt`.
- **Pending user-approved local install & GitHub publish** (unsandboxed interactive prompts timed out earlier during v0.8.4; run once back at keyboard):
  ```powershell
  Start-Process -FilePath 'H:\Strata\releases\Strata-0.8.5-windows-x64-setup.exe' -ArgumentList '/S','/UPDATE' -Wait
  Copy-Item -Recurse -Force 'H:\Strata\releases\v085-engine-clean\0.8.5-windows-x86_64-cuda-cuda13' "$env:LOCALAPPDATA\Strata\components\engine\0.8.5-windows-x86_64-cuda-cuda13"
  git push origin main v0.8.4 v0.8.5
  git tag -f latest HEAD; git push -f origin refs/tags/latest
  gh release create v0.8.5 'H:\Strata\releases\Strata-0.8.5-windows-x64-setup.exe' 'H:\Strata\releases\SHA256SUMS-v085.txt' --title "Hakua v0.8.5 (Gen-N: RH-True + SM120 Fusion + 26.59 t/s)" --notes-file '_docs\2026-11-27_v085-release-notes.md' --latest
  ```
- **Limits**: `releaseQualified=false`, unsigned local Windows NSIS build; RAM/commit/disk floors unchanged.
