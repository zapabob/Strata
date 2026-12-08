# Strata standard benchmark: NVIDIA GeForce RTX 3080, NVIDIA GeForce RTX 5060 Ti

Protocol `strata-qwen38-thinking-v1-draft.1` (draft), run `20261208T104850Z-4f02c285`, started 2026-12-08T10:48:50Z. **Status: nonconforming.**

Written by `strata bench run`. The machine-readable result is [results.json](results.json); every request, its raw usage and timings and the client event offsets are in [outputs.jsonl](outputs.jsonl).

This run is not a complete standard result:

- no model file could be hashed

## Hardware and software

- GPU: NVIDIA GeForce RTX 3080; NVIDIA GeForce RTX 5060 Ti
- CPU: AMD Ryzen 5 4500 6-Core Processor; RAM: 47.9 GiB
- Storage of the model files: not measured
- OS: Windows 10.0.26300; drivers: not measured; runtime: not measured
- Strata commit: `79f7c45025d7e9090238ff27fa0f5bf7b91cb631`; engine not measured; source build
- Background work: not measured

## Model and configuration

- Model: qwen3.8-flash-next-q2_0; quantization Q2_0; revision not measured; source revision not measured
- Files: not measured
- Track: **custom** (no notes given by the operator)
- Context 32768 tokens; server capacity 1 slot(s)
- Sampling: temperature 1.0, top_p 0.95, top_k 20, min_p 0.0, presence_penalty 0.0, repetition_penalty 1.0, reasoning_effort xhigh; thinking on, preserved
- Engine options: `config.json`; chat template: `provenance/chat_template.jinja`

## Method

The frozen requests of `bench/prompts/standard-v1` (corpus `809d234e7372ce7d...`) were sent over loopback HTTP, streaming, one at a time, in this order: 1 warm-up (excluded), 3 repetitions of the short, 4K and 16K prompts, and the twelve sanity checks. Prompt and decode speed are the engine's own `timings`; time to first token is the client's monotonic clock from dispatch to the first nonempty reasoning, answer or tool-call delta. No request was retried. Time after the model loaded: 0 min 0 s.

## Results

| Case | Prompt tok/s | Decode tok/s | TTFT s | First answer s | Total s | Capped |
| --- | --- | --- | --- | --- | --- | --- |
| short | n/a | not measured | 0.01 (0.01-0.02) n=3 | 0.01 (0.01-0.02) n=3 | 0.0 (0.0-0.0) n=3 | 0/3 |
| prompt-4k | not measured | not measured | 0.02 (0.01-0.02) n=3 | 0.02 (0.01-0.02) n=3 | 0.0 (0.0-0.0) n=3 | 0/3 |
| prompt-16k | not measured | not measured | 0.03 (0.03-0.03) n=3 | 0.03 (0.03-0.03) n=3 | 0.0 (0.0-0.0) n=3 | 0/3 |

Cells are median (min-max) n=samples. Short is a prompt of about 80 tokens: its prompt rate is dominated by the fixed cost of a request, so it is not shown; read prompt speed from prompt-4k and prompt-16k. Capped = requests that reached the 512-token cap, reasoning and answer together. A capped request's total time is the time to the cap, not to an answer, and it has no first-answer time when it was still reasoning.

| Phase | Planned | Completed | Truncated | Failed | Skipped |
| --- | ---: | ---: | ---: | ---: | ---: |
| warmup | 1 | 1 | 0 | 0 | 0 |
| performance | 9 | 9 | 0 | 0 | 0 |
| sanity | 12 | 12 | 0 | 0 | 0 |
| concurrency | 0 | 0 | 0 | 0 | 0 |

Sanity checks: **0 of 12**.

| Case | Result | Reason |
| --- | --- | --- |
| I1 | fail | the answer is not one strict JSON value (Expecting value: line 1 column 1 (char 0)) |
| I2 | fail | the answer is not one strict JSON value (Expecting value: line 1 column 1 (char 0)) |
| I3 | fail | the answer is not one strict JSON value (Expecting value: line 1 column 1 (char 0)) |
| I4 | fail | the answer text differs from the expected text |
| R1 | fail | the answer text differs from the expected text |
| R2 | fail | the answer text differs from the expected text |
| R3 | fail | the answer text differs from the expected text |
| R4 | fail | the answer is not one strict JSON value (Expecting value: line 1 column 1 (char 0)) |
| T1 | fail | expected one structured tool call, got 0 |
| T2 | fail | expected one structured tool call, got 0 |
| T3 | fail | expected one structured tool call, got 0 |
| T4 | fail | expected one structured tool call, got 0 |

## Failures, exclusions and limitations

- No request failed.
- Excluded from speed summaries: performance-prompt-16k-r1: decode_tps is not available for this request
- Excluded from speed summaries: performance-prompt-16k-r1: prompt_tps is not available for this request
- Excluded from speed summaries: performance-prompt-16k-r2: decode_tps is not available for this request
- Excluded from speed summaries: performance-prompt-16k-r2: prompt_tps is not available for this request
- Excluded from speed summaries: performance-prompt-16k-r3: decode_tps is not available for this request
- Excluded from speed summaries: performance-prompt-16k-r3: prompt_tps is not available for this request
- Excluded from speed summaries: performance-prompt-4k-r1: decode_tps is not available for this request
- Excluded from speed summaries: performance-prompt-4k-r1: prompt_tps is not available for this request
- Excluded from speed summaries: performance-prompt-4k-r2: decode_tps is not available for this request
- Excluded from speed summaries: performance-prompt-4k-r2: prompt_tps is not available for this request
- Excluded from speed summaries: performance-prompt-4k-r3: decode_tps is not available for this request
- Excluded from speed summaries: performance-prompt-4k-r3: prompt_tps is not available for this request
- Excluded from speed summaries: performance-short-r1: decode_tps is not available for this request
- Excluded from speed summaries: performance-short-r1: prompt_tps is not available for this request
- Excluded from speed summaries: performance-short-r2: decode_tps is not available for this request
- Excluded from speed summaries: performance-short-r2: prompt_tps is not available for this request
- Excluded from speed summaries: performance-short-r3: decode_tps is not available for this request
- Excluded from speed summaries: performance-short-r3: prompt_tps is not available for this request
- Prompt-prefix reuse is the shared template prefix only; the cache was not emptied between requests, and the expert cache stays warm and evolves. These are not cold-model measurements.
- Output caps include reasoning; a request that reaches its cap is `truncated` and fails its sanity check.
- The runner cannot see other programs on the machine, the repeat-stop and loop-recovery switches of the server, or the quantization repository's revision; see `missing` in results.json for every value it could not read.
- The server had answered no request before this run (a freshly loaded engine).
