# bias[b] alignment: the light-cone's exact score matches `qsa_index_kernel` exactly

Status: the next iteration's design (not yet implemented).  Recorded 2026-12-09, after the
byte-identity A/B taught its method lesson and the scoring difference was measured.

## The measured difference

The dense selection scores a block b as (`qsa_index_kernel`, engine/src/kernels/cuda/qsa.cu):

```
per head h:  dot_h = <pooled[b], q_idx[h]>          accumulated in FP64 (__dmul_rn/__dadd_rn)
score(b)  =  sum_h ReLU(dot_h) + bias[b]            bias from the WeightTable, may be null
```

The light-cone's exact score (`hp23_warp_exact_fp32_score`,
engine/include/strata/kernels/hp_lightcone_qsa_decode_v23.hpp) computes the same
per-head ReLU structure in **FP32** and **omits `bias[b]`**.  Near-ties can therefore
flip between the two selections, and a block whose `bias[b]` carries it into the top-K
under the dense formula can be pruned by the light-cone's bounds, which never see the
bias.

## The alignment, in three small pieces

1. **Tier 1 (the L1 metadata).**  When the L1 cluster metadata is built
   (`build_l1_metadata`, the bridge's host-side port), compute one extra scalar per
   cluster: `max_bias[c] = max_{b in c} bias[b]` (a cluster whose blocks all lack a bias
   carries 0).  Add it to every upper bound the cluster publishes: an upper bound that
   ignored a bias a member may add was unsound the moment the dense formula had one, so
   this closes a soundness gap as well as the numeric one.
2. **Tier 2 (the exact score).**  `hp23_warp_exact_fp32_score` gains the bias: the
   caller passes `bias + b` and the kernel adds it after the per-head ReLU sum, matching
   `qsa_index_kernel`'s order of operations.  The accumulation stays FP32 for now; a
   follow-up can move the per-head accumulation to FP64 (`__dmul_rn/__dadd_rn` and the
   double shuffle) at a small throughput cost on the survivors only.
3. **The bridge.**  The bridge already receives the engine's tensors for the step; it
   passes `bias` (the WeightTable's QSA index bias) into the launch the same way it
   passes `pooled` and `q_heads`.  The bias may be null (the models without one): a null
   bias means every `max_bias[c]` is 0 and the Tier 2 addition is a no-op, which is the
   exact behaviour the current wired build has.

## The v31 soundness argument, unchanged

The v31 upper-bound soundness (`directional_time_vector_lightcone_pruning_sound`) prunes
a cluster only when its upper bound is below the current k-th exact score.  With the
bias folded in:

- the upper bound grows by `max_bias[c]` (the largest bias any member may add), so no
  member's true score can exceed the published bound - the zero-false-negative property
  is preserved;
- the exact scores compared against the bound carry the same `bias[b]` the dense
  selection would give them, so the "exact" in Exact Top-K means the same set the dense
  path would choose.

The bias is a per-block additive constant known before the scoring pass; it does not
depend on the query, so the time-vector directional bound's structure is untouched.

## What this buys

- The light-cone's Exact Top-K becomes the dense path's set by construction, not by the
  empirical observation that near-ties rarely flip.
- Models whose QSA bias is informative (the positional or learned per-block biases) stop
  being a correctness cliff for the light-cone.
- The FP64 accumulation follow-up, if taken, removes the last numeric difference; the
  cost is one double-precision warp reduction per survivor per step.

## The test plan

- The bench's Exact=16/16 re-run with a synthetic non-zero `bias[b]` (the current bench
  runs with no bias, which is why the difference never showed there).
- The serving A/B re-run with the byte-identity criterion replaced by the paired-run
  method the control experiment taught (the same-config variance first, then the
  gate-on delta beyond it).
