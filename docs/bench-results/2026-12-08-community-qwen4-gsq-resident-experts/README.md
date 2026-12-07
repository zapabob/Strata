# Qwen4-35B-A3B GSQ-RCO IQ3_S on RTX 5060 Ti 16 GB (sm_120) + RTX 3080 10 GB (sm_86): the expert-residency ladder, and the n-gram integrity effect on draft acceptance

- **Date**: 2026-12-08 (JST)
- **Hardware**: AMD Ryzen 5 4500 (6c/12t), 48 GiB RAM (75.9 GiB commit limit), RTX 5060 Ti 16 GB (`sm_120`) + RTX 3080 10 GB (`sm_86`), both cards in one layer split, CUDA 13.5, the locally built q4_lite engine (`strata-gsq-iq3s.exe`, engine 0.1.75.x)
- **Model**: Qwen4-35B-A3B GSQ-RCO IQ3_S trunk40 (the PLE n-gram table and the MTP draft block split out of the GGUF; 4,539 profiled expert slots, 5.16 GiB)
- **Method**: direct single-request OpenAI timings (`/v1/chat/completions`, `max_tokens` 320, temperature 0.6, the same Japanese prompt every run), 1 untimed warmup + 2 timed runs per configuration. Not the standard suite.

## 1. The expert-residency ladder (the same prompt, the same cards)

| configuration | decode | prompt | draft accepted | note |
|---|---|---|---|---|
| `--spec 2`, drafters effectively unused | 7.2 / 8.7 / 7.7 tok/s | 9.8-20.9 | 0 of 0 | the IQ3_S pack refuses to start without `--spec T (T>=2)`, so the floor is spec 2 |
| `--spec 4 --suffix-draft 3` + `--mmap-experts` + expert-cache 4096 (5.16 GiB) | 20-30 tok/s sustained | ~11-21 | **0 of 0** | the accepted count was 0 because the n-gram file was incomplete (see §2); every draft was wasted compute |
| **`--resident-experts`** (all 4,539 experts resident, ~15.5 GiB across both cards, `--max-context 32768`) | **47.3 / 64.8 tok/s** | 90.7-91.1 | **41 of 67 (61%)** | ready in 160 s (the cache fill step disappears); VRAM 12.7 + 8.0 GiB |

The ladder's step from ~20-30 to ~47-65 is the residency change alone. The spec path is the fast path for this model: with the drafters unusable the decode drops to 7-9 even though the expert reads disappear from the picture.

## 2. The n-gram file integrity decides the draft acceptance

The serving PLE n-gram table (`Qwen4-35B-A3B-ngram-IQ4_NL.gguf`, 10.73 GiB) had been left incomplete by an earlier download. While it was broken the engine still started and served: every request came back 200, the answers were fine, and the only symptom was `drafts accepted 0 of 0`/`0 of 3` in the timings - the drafter proposed, nothing was accepted, and the decode paid for the proposals. After re-downloading the file the same server shape reports **5 of 6 accepted** and the resident-experts run carries 61% acceptance.

An API consumer cannot tell a broken drafter from a slow model: the request succeeds, the tokens arrive, and the only clue is one field in the timings object. Worth a line in the serve's own status output (a "drafts accepted 0 of N over the last M requests" notice), so the operator is pointed at the PLE file.

## 3. What the pack's own floor costs

The GSQ pack requires `--spec T (T >= 2)` at start: a purely undrafted start is not available for this quant, so the residency ladder's floor is spec 2, not spec off. With the n-gram repaired the spec 2 floor was not re-measured; the 47-65 figures above are spec 4 with the suffix drafter on.

## 4. Not measured here

- The 131K-context row (the residency run pinned `--max-context 32768` so the ~15.5 GiB expert set fits the 26 GiB of VRAM alongside the KV; a `--kv-resident` variant is untested).
- The standard benchmark suite; everything above is direct single-request timings.
- The Q4_K_M MouseWurX trunk (a separate quant whose 10,240 experts fit resident on the same cards; its own run is recorded separately).
- General model quality, full-window inference and GPU concurrency.

## 5. Reproduction

```
strata launch --family qwen4 --model <the GSQ-RCO IQ3_S trunk40 config> --yes --no-tui
# the config: --gpu 0,1 --layer-split auto --spec 4 --suffix-draft 3
#             --resident-experts --max-context 32768 --kv int8 --ple-io mmap
#             --prefill 4096 STRATA_PIN_RESERVE_MIB=1280 STRATA_VRAM_FREE=device
```

The Q4_K_M MouseWurX trunk on the same cards measured decode 37.7 tok/s with `--spec 4 --suffix-draft 3` active and 0 of 0 accepted - the same incomplete-drafter symptom; its no-draft run is pending.
