# Universal GGUF — four-layer orthogonal oracle

Strata's zero–llama.cpp `strata-universal` runner is organized so one **C11 scalar** path is the golden
reference and CUDA 13.5 (sm_86 / sm_120) is a fast mirror. Do not duplicate per-family oracles.

## Layer 1 — Weight codec (37 raw GGUF types in the CMake build)

| Primitive | Golden | Mirror |
|-----------|--------|--------|
| `dequant_row` | `strata_cpu_dequant_row` (`universal_cpu_quant.c`) | `cuda::dequant_f32`, `cuda::dequant_f16` |
| `dot_vec` / GEMV row | `strata_cpu_vec_dot_q` | `cuda::gemv_f32` |

Same `StrataGgufQType` dispatch table on CPU and CUDA. GSQ-RCO mixed quant is per-tensor `qtype` only.

The C11 and CUDA paths share the raw codec for the following ten additional formats.
The [independent C++20 audit](../../tests/muse_glimmer/FP64_AUDIT.md) extracts the
stored values in FP64 and tests CPU, CUDA, half conversion and dot products. Its
[per-type measurements](../../tests/muse_glimmer/fp64_top_results.csv) cover the
37 raw formats. Full-model execution requires separate qualification.

| Stored type | Elements per block | Bytes per block |
|-----------|-------------------:|----------------:|
| Q1_0 | 128 | 18 |
| F8_E4M3 | 1 | 1 |
| PQ2_0, PTQ1_0 | 128 | 34, 28 |
| TQ2_T, TQK6, TQK7 | 128 | 34, 26, 30 |
| TQP5, TQP6, TQP7 | 128 | 42, 50, 58 |

The matrix product uses stored coordinates. Gyro projections and Prism models carrying
`prism.hadamard.*` require a matching activation transform in a dedicated engine.
Universal rejects them before inference. Separate architecture, routing and scaling
requirements still apply to other models.

CMake verifies the local 4096-word numerical fixture during configuration. Direct C11 or
CUDA compilation without the table supports 31 formats. To include the six trellis formats
in a direct build, run `cmake -DUQ_OUTPUT=<build-dir> -P engine/src/universal_gguf/trellis_data.cmake`
from the repository root. Add that directory to both compiler include paths and define
`STRATA_UQ_TRELLIS=1` for both translation units.

With `STRATA_BUILD_TESTS=ON`, build `universal_codec_test` and run
`ctest -R universal_codec --output-on-failure` in the build directory. The tests cover
known values, all 256 FP8 codes, dot products and directory checks on the scalar and
runtime-selected CPU paths. CUDA and independent FP64 comparisons are separate.

## Layer 2 — Residual and norm contract

Independent nodes: pre-mixer norm, mixer delta, **residual add before post-attn norm**, post-attn norm on
the residual sum (FFN input), FFN norm (or parallel-residual branch from pre-block `x`), post-FFN norm on
delta before second residual.

Golden semantics are documented in `CpuUniversalRunner::forward_token` (`universal_cpu.hpp`). GPU must
match order, not reuse llama.cpp naming alone.

**Diagnostics:** `--dump-hidden DIR` writes `L%02d_mixer.f32` / `L%02d_ffn.f32` after each stage (CPU).

## Layer 3 — Sequence mixer (four kinds)

| `LayerMixer` | CPU | CUDA |
|--------------|-----|------|
| `Attention` | yes | yes |
| `QSA` | yes | partial (indexer host assist) |
| `Mamba2` | yes | yes |
| `GDN` | yes | pending |

## Layer 4 — Channel mixer

Dense SwiGLU / GeGLU / plain GeLU and MoE (+ shared expert). mHC / quality-guarded routing lives in
family engines; add as contract nodes when ported.

## Parity harness

- In-process: `STRATA_CPU_ISA=scalar` vs default AVX2 (`universal_cpu_isa`).
- Cross-backend: `tools/verify_universal_oracle.py` (move ground truth from external llama.cpp to scalar CPU).
- Production goal: logits top-100 Jaccard + stage hidden max error in one command.

## Phase roadmap

1. GPU layer-2 contract (post-attn on residual sum; parallel residual) — **done in `universal_gpu.cu`.**
2. Extend independent per-type dequantization and dot checks to all CUDA paths.
3. GDN CUDA mirror of `run_gdn_layer`.
4. QSA indexer device-complete + tail-page assertions.
5. Export codec dispatch to main `strata` CUDA family paths.
