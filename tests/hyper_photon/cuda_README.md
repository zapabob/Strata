# CUDA PHOTON numeric patch: proof envelope and regressions

## Status

The scalar helpers in the production CUDA source were executed on CPU through a directed-rounding emulator. The ordinary optimized run and AddressSanitizer/UndefinedBehaviorSanitizer run passed. LeakSanitizer cannot operate in the current traced environment; that check was disabled for the sanitizer run. CUDA compilation, kernel execution, compute-sanitizer, timing and full-engine integration have **not** run: this environment has no CUDA/HIP compiler or GPU.

`cuda_extract.py` extracts production source verbatim at test time. No copied implementation is maintained in a generated checked-in header. The CPU test exercises production scalar helpers; it separately models two permitted local FP32 contraction patterns, the original 32-lane XOR tree, and FTZ on/off. These CPU models do not establish actual CUDA code generation or bit parity.

The device harness extracts the actual baseline scorer, radix selector, PHOTON builders, numeric helpers, coarse/fine kernels and state/work public launcher. The supplied source bundle lacks `qsa.hpp`, so this standalone harness supplies test-only step and shape definitions for the four used fields. It checks real kernel arithmetic and launch behavior, **not** compatibility with the missing full-engine ABI/build.

## Numeric changes and proof assumptions

For exact pruning, `STRATA_PHOTON_ROUTER_EPS` must be zero. Nonzero values remain an explicitly approximate score-substitution mode and are outside the exactness argument.

The reference is the existing four-head FP32 warp scorer: four coordinates per lane, five XOR shuffle additions (offsets 16, 8, 4, 2, 1), ReLU of each head, then head accumulation in original order. The scorer expressions, reduction, tail bonus and tie ordering were preserved. Different CPU/GPU contraction choices can produce different cancellation examples; the device harness prints its **actual original-kernel** result instead of assuming the CPU result is universal.

1. **Geometry.** Each center is a finite stored float. Double arithmetic avoids overflow in the old float `(lo+hi)/2`; the center can be inexact because extents are measured from the actual stored center. Extents, squared distances, sums, square roots, and L2 child-radius additions round outward. Tiny positive stored upper quantities are raised to `FLT_MIN`; tiny stored lower quantities become zero, so FTZ cannot invalidate the envelopes. Subnormal source keys, nonfinite keys, invalid metadata and unrepresentable radii propagate an unknown bound `[0,+Inf]`.

2. **Dot products and joint subsets.** Each center dot has independent directed double lower/upper sums. The box extent and ball norm are upper bounds; their minimum remains an upper bound. Subset coefficients are directed double intervals formed from the original float queries. Thus the exact componentwise subset sum is enclosed even when a double addition itself rounds. The previously failing `2^-23`/`2^20` example is covered before its dot is evaluated; no final-dot-only tolerance is used.

3. **Actual FP32 score.** Let `A` be an upper bound on the sum of absolute original-head products over all heads and dimensions. The group computes it as `sum_h,d |q[h,d]| * (|center[d]|+extent[d])`, outward. This is sensitive to cancellation even when the final dot is near zero. A head's operation path is at most one multiplication, three local additions and five warp additions: nine. Including all four head accumulations gives a conservative maximum path of thirteen, and there are at most `4*(128+127)+4 = 1024` relevant arithmetic nodes. With `u=2^-24`, the implementation evaluates

   `E(A) = gamma_13*A + 2048*FLT_MIN`, where `gamma_13 = 13u/(1-13u)`,

   using directed double arithmetic. ReLU is 1-Lipschitz. The additive term covers gradual-underflow or FTZ result errors, propagated by less than two because `(1+u)^13 < 2`. FMA contraction reduces the operation count. This assumes the existing reduction/order, standard CUDA FP32 nearest arithmetic with optional FMA/FTZ, and explicit directed FP64 operations; arbitrary unsafe arithmetic reassociation or different future score kernels require a new argument.

4. **Operands and overflow.** Raw bit checks reject nonfinite and nonzero subnormal query/key operands from certification, since FTZ can change multiplication inputs. If `A > FLT_MAX/2`, bounds become `[0,+Inf]`; finite input values alone cannot rule out overflowing or NaN FP32 intermediates. The half-maximum reserve keeps products, partial dots and head sums away from overflow when certification succeeds. This fallback retains baseline scoring, including the baseline's existing behavior for nonfinite values.

5. **Final intervals and DoSA.** Both real independent-head and joint-subset envelopes receive the original-head score error once: lower minus `E`, upper plus `E`, with outward float conversion. For DoSA, directed double norms bound remaining real head contributions. A current rounded prefix and the full rounded score each differ from their real counterpart by at most `E`; therefore `prefix + remaining + 2E` bounds the final baseline score. A nonfinite norm, invalid operand or unprovable overflow bound disables DoSA for that block.

6. **Thresholds and ties.** All prune sites require a positive finite threshold and use strict `<`. Unknown/NaN/Inf upper bounds retain work. Nonfinite lower bounds supply zero cutoff evidence. Merging a nonfinite threshold disables pruning, preventing `Inf-Inf`/NaN from making compaction silently drop groups. Explicit L2 rejection markers are honored only when the merged cutoff remains valid. Protected groups, protected blocks and incomplete tails remain reachable.

## Coverage and ownership changes

The PHOTON state/work launcher deliberately ignores `active_blocks` and launches/clears over `max_blocks`. Device `steps` remains the valid-range authority. This prevents a stale/small host hint from leaving UB/LB or scores uninitialized for groups later consumed by threshold/compaction/fine kernels. Callers must still supply valid steps (`0 <= n_bid < max_blocks`), correct buffer sizes, and metadata built for all referenced keys.

The per-device global auto scratch pool was removed. Its host mutex did not cover asynchronous device use, allowing cross-stream overwrite or reallocation while earlier work was live. `qsa_block_scores_photon_auto` now returns false without allocating or launching, using its existing caller's baseline fallback. Explicit caller-owned state/work and scratch APIs retain hierarchical pruning. Callers must still keep those buffers alive, initialize them, and order writes against reads; distinct concurrent calls need separate work buffers and properly synchronized state updates. This patch does not claim to validate every external session's ownership discipline.

Directed double bounds cost more arithmetic/registers than the old fixed margin. Loose intervals under severe cancellation or overflow intentionally reduce pruning. The useful-pruning regression proves the feature is still exercised; throughput, register pressure, occupancy and end-to-end performance are unmeasured.

## CPU checks

From the patch repository root:

```bash
python tests/hyper_photon/cuda_extract.py host /tmp/photon_cuda_host/cuda_scalar_generated.hpp
g++ -std=c++17 -O2 -frounding-math -fno-fast-math -ffp-contract=off \
  -I/tmp/photon_cuda_host tests/hyper_photon/cuda_host_regression.cpp \
  -o /tmp/photon_cuda_host/regression
/tmp/photon_cuda_host/regression

g++ -std=c++17 -O1 -g -frounding-math -fno-fast-math -ffp-contract=off \
  -fsanitize=address,undefined -fno-omit-frame-pointer \
  -I/tmp/photon_cuda_host tests/hyper_photon/cuda_host_regression.cpp \
  -o /tmp/photon_cuda_host/regression_san
ASAN_OPTIONS=detect_leaks=0 /tmp/photon_cuda_host/regression_san
```

Checks include both cancellation counterexamples, the subset counterexample, safe joint tightening, center/radius/score overflow, subnormal and nonfinite inputs, finite-threshold and exact-tie rules, and 128 deterministic stress groups with two local contraction models and FTZ on/off. For each stress score and every head prefix, DoSA must retain a candidate at an equal cutoff.

## Device checks to run on target hardware

Use the installed CUDA toolkit and an architecture supported by that toolkit and GPU. The example uses `sm_86`; change it to the target architecture (e.g. `sm_120` with an appropriate toolkit).

```bash
python tests/hyper_photon/cuda_extract.py device /tmp/photon_cuda_device/cuda_production_generated.cuh
nvcc -std=c++17 -O2 -arch=sm_86 -I/tmp/photon_cuda_device \
  tests/hyper_photon/cuda_regression.cu -o /tmp/photon_cuda_device/regression
/tmp/photon_cuda_device/regression

nvcc -std=c++17 -O2 -arch=sm_86 --fmad=false -I/tmp/photon_cuda_device \
  tests/hyper_photon/cuda_regression.cu -o /tmp/photon_cuda_device/regression_no_fma
/tmp/photon_cuda_device/regression_no_fma

nvcc -std=c++17 -O2 -arch=sm_86 --use_fast_math -I/tmp/photon_cuda_device \
  tests/hyper_photon/cuda_regression.cu -o /tmp/photon_cuda_device/regression_fast
/tmp/photon_cuda_device/regression_fast

compute-sanitizer --tool memcheck /tmp/photon_cuda_device/regression
compute-sanitizer --tool initcheck /tmp/photon_cuda_device/regression
compute-sanitizer --tool synccheck /tmp/photon_cuda_device/regression
```

The harness exercises actual L1/L2 geometry containment, cancellation within/across lanes, the `.25` subset winner against `.2` competitors, infinite scores/ties, injected Inf/NaN cutoffs, ordinary pruning, partial DoSA rejection, exact selected IDs and surviving score bits, protected/tail blocks, two queries with unaligned score-row stride, `active_blocks=1` versus `n_bid=768/1024`, and CUDA graph capture. After this standalone test, compile the complete engine and run session/stream integration and performance tests; those need dependencies and hardware not supplied here.

## Intrinsic contracts

The directed intrinsics and conversion names are documented by NVIDIA:

- [CUDA floating-point arithmetic and compiler flags](https://docs.nvidia.com/cuda/archive/13.2.0/floating-point/index.html)
- [Double precision rounding intrinsics](https://docs.nvidia.com/cuda/archive/12.8.2/cuda-math-api/cuda_math_api/group__CUDA__MATH__INTRINSIC__DOUBLE.html)
- [Type casting intrinsics](https://docs.nvidia.com/cuda/cuda-math-api/cuda_math_api/group__CUDA__MATH__INTRINSIC__CAST.html)

These document the primitive operations; the score/tree error argument above is specific to this implementation.
