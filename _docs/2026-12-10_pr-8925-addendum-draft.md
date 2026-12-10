**Addendum: the fresh-prefill depth ladder to 1M on RTX 5060 Ti + RTX 3080 (bias-aligned build v0.11.13)**

Following this report's serving measurements, the fresh-prefill throughput was measured across the context ladder on the same machine (the layer split across both GPUs, `STRATA_KV_ROT=1`, gate off, `--prefill auto` = the 32,768-token chunks the engine logs; each point is one fresh prefill, the question asks for the record count and the answer was checked):

| context | prompt tokens | prefill wall | prefill tok/s | answer |
|---|---|---|---|---|
| 131K | 123,954 | 45.3 s | 2,738-2,844 (two runs) | correct |
| 262K | 256,962 | 262.4 s | 979.1 | correct ("12500") |
| 524K | 514,208 | 358.2 s | 1,435.6 | "25001" (the 25,000-record log, off by one) |
| 1M | 1,007,475 | 918.5 s | 1,096.8 | correct |

Observations, with limits:
- **The curve is non-monotonic** (979 at 262K, then 1,436 at 524K). Three candidate models were fitted: the exact quadratic through the three points has its minimum at d ≈ 363K (it reproduces the dip and the recovery, but its extrapolation is not physical); a linear + quadratic time model through the 124K and 524K points (the "no dip" model) predicts 894 tok/s at 1M; a sigmoid penalty with the transition at 260K — which matches the KV resident window (32K tokens) exhausting — predicts 1,057 tok/s. A power-law fit gives 590.
- **Leave-one-out: two points do not predict the third** (the linear+quadratic model's errors are −70%/+116%/−70% depending on the held-out point) — the 1M measurement is required, and the `STRATA_PREFILL_TIMING` phase profile is what will identify the mechanism behind the dip.
- The engine's own counters point at where to look: the KV VRAM hit rate falls with depth (95.3% of block reads at 124K → 69.3% at 256K), and the expert tiers' file/RAM blob reads accumulate 62.4 GB over the session, while the decode-side expert cache stays at 98.7-99.4% hits.
- **1M is this machine's practical ceiling**: at 1M tokens the int8 KV pool is ~11.7 GiB, which beside the model (11.5 GB) and the host expert arena (19.0 GB) leaves the 48 GB box nearly full; 1.5M would need ~48 GiB total.

The 1M point completed the ladder: 1,007,475 prompt tokens at 1,096.8 tok/s (918.5 s), the answer correct — the plateau past 264K holds to 1M, and 1M is this machine's practical ceiling (the int8 KV pool ~11.7 GiB + the model 11.5 GB + the host expert arena 19.0 GB against the 48 GB box). The `STRATA_PREFILL_TIMING` phase profile on the 124K prefill (the 27 phases, the GPU timeline 94,708 ms) located the bottleneck: the PLE row reads **56,070 ms (59.2%)** and the copy waits 15,080 ms (15.9%), while the QSA indexer measured **39 ms (0.04%)** — so the opt-in QSA scorer A/B (`STRATA_SELECT_TWO_PASS=1`, `STRATA_SELECT_F16=1/2/3`, `STRATA_SELECT_TC_V2=1`) and the chunk-size sweep were ruled out without running: no scorer change can move a 0.04% phase. The mechanism behind the 262K dip stays unattributed (the three fitted models disagree; the KV VRAM hit rate falls 95.3% → 69.3% from 124K to 256K, which is the recorded lead).


**The I/O-mode and pipe A/B (the fresh 124K prefill, all answers correct):** the engine's own warning measured the PLE direct reads at 5-7 MB/s of random 4 KiB reads on this machine, so the documented `--ple-io mmap` was tried: 2,053 tok/s — 26% SLOWER than the direct mode's 2,790 (the 40-100x gain is not reproducible on this storage); not adopted. `--prefill-pipe 1` made the cold prefill 1.4x slower (1,940 tok/s); not adopted. The measured lever that DID hold: the same prompt repeated reads back at 0.3-0.5 s (the prefix reuse, 89-100x), gated by the free-RAM floor — the engine logs "conversation cache off: not enough free RAM to park conversations" when the box is tight. The PLE row reads (59.2% of the prefill) need the residency-cache design to move further; recorded as the next engineering item.


**The `--ple-io ram` trade (the PLE table locked in RAM against the expert arena) did not start reliably on this 48 GB box** — three attempts (the locked table + the arena fallback + the startup watchdog interact, the documented #1425/#2090 family), so the direct mode stays. The measured conclusion for the fresh prefill on this machine: **the direct mode at ~2,790 tok/s is the configuration**, the pipe and the mmap variants are slower, the QSA indexer is 0.04% of the profile (the two-pass scorer cannot move the needle), and the big measured lever is the prefix reuse (89-100x) gated by the free-RAM floor. The PLE hot-row VRAM cache (the design's §6) is the recorded next engineering item.

**The mHC shrinkage A/B (the opt-in `STRATA_HC_SHRINK`, the non-expansive mixture with the weight sum <= 1):** three variants on the SAME 200 GSM8K and 240 MMLU questions (the paired design, the answers scored identically; `alpha=0` is byte-identical to the release default):

| variant | GSM8K (200) | Wilson 95% CI | MMLU (240) | GSM8K mean wall |
|---|---|---|---|---|
| baseline (alpha=0) | 96.5% | [93.95, 99.05] | 51.25% | 3.87 s |
| shrink-025 (alpha=0.25) | 97.5% | [95.34, 99.66] | 48.75% | 9.37 s |
| shrink-050 (alpha=0.5) | 97.0% | [94.64, 99.36] | 47.50% | 3.21 s |

- The McNemar test on the GSM8K pairs (baseline vs shrink-025): only_a=1, only_b=3, **p=0.625** — no significant difference, and the three Wilson CIs overlap almost completely.
- The MMLU shows a slight declining trend (-1.25 pt per alpha step) under the zero-shot letter constraint (`max_tokens=8`, which also caps the model's true MMLU well below its CoT level); the shrinkage effect and the constraint's contribution cannot be separated at this n — recorded as such.
- The latency: the shrink-050 wall (3.21 s) is below the baseline (3.87 s); the shrink-025 wall (9.37 s) carries a connection anomaly in its run and is not attributed to the shrinkage.
- The conclusion: **alpha=0 stays the default**; the shrinkage remains the opt-in experimental feature whose divergence guard (the weight sum <= 1, the /4-normalized gr_mix) is proven and was preserved at every alpha. The planted-needle quality check at alpha=0.5 hit 5/5 needles and the multihop — no retrieval degradation measured.


**The thinking-template note** (a serving trap others may hit): this model's chat template turns thinking on when `enable_thinking` is undefined, and the serve reads that field **only** from `chat_template_kwargs` — a top-level `enable_thinking` never reaches the template, and with a small `max_tokens` the reasoning consumes the whole budget and the visible content comes back empty. The working request carries `chat_template_kwargs: {"enable_thinking": false}`.
