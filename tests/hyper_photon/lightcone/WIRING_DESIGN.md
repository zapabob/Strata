# Light-cone v2.3 → QSA serving path: the wiring design

2026-12-09. The design for wiring `hp_lightcone_qsa_decode_v2_3.cuh` into the
engine's QSA decode pipeline (`qsa_index_step` → `topk_512_step`), gated
opt-in so the default path stays byte-identical.

## The measured premise (why this is worth wiring)

- The PCIe-offload regime (the real 131K+ serving shape): the light-cone
  pipeline runs 0.53-0.87 ms/step against the strong dense's ~6.0 ms —
  **10.35x (3080) / 11.35x (5060 Ti) at alpha = 1.0**, 6.92x / 7.03x at the
  alpha = 0.3 Pareto point, Exact = 16/16 everywhere (v2.3 bench, both cards).
- The VRAM-resident regime: the strong dense wins (0.28-0.41x) — the gate must
  be able to pick the dense path per request, not per build.

## The integration point

`engine/src/kernels/cuda/qsa.cu`, the per-step decode sequence:

    qsa_index_step(...)   ->  [REPLACE when gated]  the light-cone seed +
    topk_512_step(...)    ->  [REPLACE when gated]  filter + exact-score +
                                                    topk stages + expand
    kv_gather_step(...)   ->  unchanged (consumes the selected token ids)
    qsa_attend_step(...)  ->  unchanged

The light-cone's `expand_block_to_token_ids_kernel` output is the
`topk_512_step` ids equivalent (the selected token ids, ascending by index) —
`kv_gather_step` consumes it unchanged.

## The state mapping (HpDeviceStateV23 ← the engine's QSA state)

| HpDeviceStateV23 field | the engine source |
| --- | --- |
| `d_l1_center` / `d_l1_res_rad` / `d_l1_key_norm` | built once from the KV pool's L1 groups (the bench's `build_l1_metadata` logic, moved into the engine); rebuilt when the pool grows |
| keys (`h_keys` in the bench) | the engine's K pool cells — the layout differs: the QSA pool is [token, head, dim] fp16 (`uint16_t* k_pool`), the light-cone expects [block, dim] fp32 — **a conversion kernel is required** (fp16 → fp32 per block, amortised per page, not per step) |
| `d_prev_q` / `d_dq` / the norms | maintained per step from the current `q_idx` (one small H2D or a device-side copy from the engine's q buffer) |
| the step counter | `st.step` (the engine's own device-resident step) — the light-cone's `step_dev` contract matches |
| `max_blocks` | `ceil(n_kv / the page size)` — the capacity must grow with the pool |

## The risks and the mitigations

1. **The fp16→fp32 conversion kernel** is the one new piece of engine code; it
   runs per page (2,048 tokens), not per step. Budget: one kernel in
   `kv_gather`'s neighbourhood.
2. **CUDA Graph capture**: the v2.3 contract is graph-capturable (fixed grids,
   device-resident counters) but the engine's capture must include the new
   launches — the capture must be re-validated with the gate on (the same
   exactness harness catches a broken capture).
3. **The capacity limits**: `max_blocks` and `max_l1` are allocated up front;
   a 262K context doubles them (the allocator must handle the growth, or the
   gate falls back to the dense path beyond the capacity).
4. **The gate**: `STRATA_HP_LIGHTCONE=1` env + a per-request capability check
   (the shapes fit, the pool is converted). The default path stays
   byte-identical. The per-request pick (not per build) because the
   VRAM-resident requests should keep the dense path.

## The validation plan (the gate on vs off, the same serve)

1. The ids equivalence: the light-cone's selected ids == `topk_512`'s ids on
   the same input (the exactness contract, five random prompts).
2. The five-round context benchmark (the 131K shape): the gate off vs on —
   the wall-clock decode, TTFT.
3. The needle 5/5 with the gate on (the retrieval under the rotated or
   unrotated KV).
4. The commit-limit check after adding the light-cone's device state.

## The implementation order

1. The conversion kernel + the L1 metadata builder in the engine (the
   per-page amortised path).
2. The gated branch in `qsa.cu`'s step path calling the light-cone pipeline
   (the orchestration wrapper `hp_lightcone_step()` written in the engine,
   sequenced exactly as the bench's `run_part_a` does).
3. The ids-equivalence harness (the gate on vs off, the same inputs).
4. The five-round A/B on the real serve.

## Implementation status (2026-12-09, on the fork's main)

The wiring landed on the fork's main (commits 8ccf1693a, e3d460884, 1318301df, with the
ensure-lifecycle fix and the `mutable` field) with these deltas from this design, all
measured:

- The keys need no conversion: the engine's `pooled` [n_bid, 128] fp32 buffer IS the
  light-cone's key layout, so the conversion kernel this design listed as risk #1 is gone
  entirely.
- The L1 metadata is built on the host from the pooled keys when the block pool grows
  (the bench's `build_l1_metadata` ported verbatim, the FP64 division kept), not per step.
- The step layout difference (the engine's token width vs the kernels' block width) is
  absorbed on device by a one-thread adapter kernel (block width = ceil(token width / 4)),
  zero D2H sync.
- The selection is a block-granularity superset of the token top-K; the block-id ->
  token-id expansion uses the v2.3 kernels' own adapter, preserving the topk_512 token-id
  contract.
- The serving engine for this model family is the q4lite build; the wiring is compiled
  into that engine and the gate (`STRATA_HP_LIGHTCONE=1`) is read once per process. The
  default path stays byte-identical.

Serving-environment findings, recorded because they cost hours: the expert arena for this
model wants 19.08 GiB of host RAM and the serve gives up after ~20 s waits when less is
available; a force-killed serve can leave the arena RAM held, and a renamed engine binary
slips a `Get-Process -Name "strata"` check. The verification plan below runs only when the
RAM floor is met (20+ GiB free measured).

Verification status: the ids-equivalence A/B (item 3) and the five-round serve A/B
(item 4) were still running when this was written; their numbers land in PR #8925 when
done, and if the wired path diverges or loses, the claim is corrected or withdrawn there.
