**Addendum: the fresh-prefill depth ladder to 1M on RTX 5060 Ti + RTX 3080 (bias-aligned build v0.11.13)**

Following this report's serving measurements, the fresh-prefill throughput was measured across the context ladder on the same machine (the layer split across both GPUs, `STRATA_KV_ROT=1`, gate off, `--prefill auto` = the 32,768-token chunks the engine logs; each point is one fresh prefill, the question asks for the record count and the answer was checked):

| context | prompt tokens | prefill wall | prefill tok/s | answer |
|---|---|---|---|---|
| 131K | 123,954 | 45.3 s | 2,738-2,844 (two runs) | correct |
| 262K | 256,962 | 262.4 s | 979.1 | correct ("12500") |
| 524K | 514,208 | 358.2 s | 1,435.6 | "25001" (the 25,000-record log, off by one) |
| 1M | ~1,000,000 | (in flight) | (pending) | — |

Observations, with limits:
- **The curve is non-monotonic** (979 at 262K, then 1,436 at 524K). Three candidate models were fitted: the exact quadratic through the three points has its minimum at d ≈ 363K (it reproduces the dip and the recovery, but its extrapolation is not physical); a linear + quadratic time model through the 124K and 524K points (the "no dip" model) predicts 894 tok/s at 1M; a sigmoid penalty with the transition at 260K — which matches the KV resident window (32K tokens) exhausting — predicts 1,057 tok/s. A power-law fit gives 590.
- **Leave-one-out: two points do not predict the third** (the linear+quadratic model's errors are −70%/+116%/−70% depending on the held-out point) — the 1M measurement is required, and the `STRATA_PREFILL_TIMING` phase profile is what will identify the mechanism behind the dip.
- The engine's own counters point at where to look: the KV VRAM hit rate falls with depth (95.3% of block reads at 124K → 69.3% at 256K), and the expert tiers' file/RAM blob reads accumulate 62.4 GB over the session, while the decode-side expert cache stays at 98.7-99.4% hits.
- **1M is this machine's practical ceiling**: at 1M tokens the int8 KV pool is ~11.7 GiB, which beside the model (11.5 GB) and the host expert arena (19.0 GB) leaves the 48 GB box nearly full; 1.5M would need ~48 GiB total.

The next addendum will carry the `STRATA_PREFILL_TIMING` phase breakdown (27 phases; the "qsa indexer" and the MoE gemm phases are the suspects for the dip), and the A/B of the opt-in QSA scorers (`STRATA_SELECT_TWO_PASS=1` with the per-query check, `STRATA_SELECT_F16=1/2/3`, `STRATA_SELECT_TC_V2=1`) and the chunk sizes (8,192/16,384 vs the auto 32,768).


**The I/O-mode and pipe A/B (the fresh 124K prefill, all answers correct):** the engine's own warning measured the PLE direct reads at 5-7 MB/s of random 4 KiB reads on this machine, so the documented `--ple-io mmap` was tried: 2,053 tok/s — 26% SLOWER than the direct mode's 2,790 (the 40-100x gain is not reproducible on this storage); not adopted. `--prefill-pipe 1` made the cold prefill 1.4x slower (1,940 tok/s); not adopted. The measured lever that DID hold: the same prompt repeated reads back at 0.3-0.5 s (the prefix reuse, 89-100x), gated by the free-RAM floor — the engine logs "conversation cache off: not enough free RAM to park conversations" when the box is tight. The PLE row reads (59.2% of the prefill) need the residency-cache design to move further; recorded as the next engineering item.


**The `--ple-io ram` trade (the PLE table locked in RAM against the expert arena) did not start reliably on this 48 GB box** — three attempts (the locked table + the arena fallback + the startup watchdog interact, the documented #1425/#2090 family), so the direct mode stays. The measured conclusion for the fresh prefill on this machine: **the direct mode at ~2,790 tok/s is the configuration**, the pipe and the mmap variants are slower, the QSA indexer is 0.04% of the profile (the two-pass scorer cannot move the needle), and the big measured lever is the prefix reuse (89-100x) gated by the free-RAM floor. The PLE hot-row VRAM cache (the design's §6) is the recorded next engineering item.

**The thinking-template note** (a serving trap others may hit): this model's chat template turns thinking on when `enable_thinking` is undefined, and the serve reads that field **only** from `chat_template_kwargs` — a top-level `enable_thinking` never reaches the template, and with a small `max_tokens` the reasoning consumes the whole budget and the visible content comes back empty. The working request carries `chat_template_kwargs: {"enable_thinking": false}`.
