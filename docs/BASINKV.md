# BasinKV on Windows

## Muse 30B in the native CUDA engine

Use the **Muse resident KV (experimental)** control in the image-capable Muse runner. Use a CUDA build with this option, the standard 52-layer model and a matching projector if you use images. The normal cache is the default. Choose **Off** and reload to restore it. The native option needs no separate local backend.

The adapter covers the 13 global layers. Sliding attention retains the original token positions. Use a single session, a context of 2,048 to 262,144 tokens, automatic or FP16 global KV and automatic prefill chunks or at most 128 rows. Set text lookahead to Auto or Off. Disable drafting, QSA, disk spill, elastic mode and fast-weight KV. A larger context reserves more host memory. Confirm the [native capabilities](../engine/tests/kv/README.md) of your build before loading weights.

The terminal can preview the same selection. Check the plan before removing `--plan` to start the engine.

```sh
strata launch --plan --family glimmer --glimmer-lookahead off --resident-kv all
strata launch --plan --family glimmer --glimmer-lookahead off --resident-kv rotate256
strata launch --plan --family glimmer --resident-kv off
```

The image runner accepts `--resident-kv all` or `--resident-kv rotate256`. The standalone executable is `strata-glimmer`. For the unified executable, use `strata --family muse-glimmer --glimmer-image` with the same options. With resident KV off, omit the flag on the native executable. The terminal checks that the child reports the expected CUDA backend, architecture, slot count and policy before accepting a session. An explicit selection in the desktop or terminal replaces a saved native cache flag, keeping other arguments such as image paths intact. Drafting and cross-request prefix reuse are disabled in this mode.

### What the measurements cover

The [independent native implementation](../engine/tests/kv/README.md) uses 16-token pages with 4 initial, 112 replaceable and 12 recent or current pages per KV head. With `all`, the selector scores closed pages and admits up to eight replacements per step and head. The match against an isolated BasinKV 0.1.1 reference covers the common fixed profile. The rotating policy is a separate experiment with its own C reference.

The following allocation counts are bytes for **one synthetic layer**, two KV heads, 16 query heads and head width 256. They came from the CUDA 13.5 tests on both an RTX 3080 and an RTX 5060 Ti. At each of eight capacities the test runs five repetitions, each with 16 warm-up and 64 measured steps. The GPU arena includes the hot rows and scratch space. The host column counts pinned storage.

| Mode | Capacity | GPU arena | Host |
| --- | ---: | ---: | ---: |
| All pages scored | 2,048 | 5,454,080 | 2,129,920 |
| All pages scored | 262,144 | 22,490,368 | 272,629,760 |
| Rotating | 2,048 | 5,321,984 | 2,263,040 |
| Rotating | 262,144 | 5,321,984 | 289,669,120 |

In `all` mode the GPU index and the work to score pages grow linearly with the context. Only the chosen rows enter the decode softmax. In `rotate256` mode the selector considers up to 256 closed pages per head and step. The rotating arena stayed at 5,321,984 bytes across all eight capacities. Model weights, other layers, display memory and process-wide allocations are outside this measurement. Total host history grows with the context limit. Dense causal prompt attention still takes quadratic work across a prompt.

The final 87-frame replay matched page assignments, ranks, INT8 codes, scales and FP16 hot values on both cards. An earlier run had a one-code INT8 discrepancy. Its cause remains unresolved. The maximum absolute error of attention against an FP64 calculation on the same selected rows was below 4.35e-7. Dropping pages is a separate source of error. In a synthetic sudden-query test, dense attention returned 1, sparse attention returned 0 and the following sparse step returned 1. A tight arithmetic tolerance cannot guarantee a correct answer on omitted facts.

### Preliminary check with Muse weights

A single greedy text run with an IQ4_XS checkpoint used an RTX 3080 and RTX 5060 Ti together. The image projector was loaded on the CPU. No image was submitted. The 8,192-token context used FP16 global and sliding KV in the normal path and the same 128-row prompt chunks in both paths. Only the following common jobs completed before the reference run was interrupted.

| Input | Prompt tokens | Matching generated IDs with `rotate256` | First different ID, counted from 1 |
| --- | ---: | ---: | --- |
| Japanese | 201 | 64 of 64 | None |
| Synthetic page wrap | 2,040 | 32 of 32 | None |
| Synthetic rotation | 6,259 | 34 of 48 | 35. Dense 1453, rotating 32022 |

The two processes used different job orders. The results show one output mismatch during the synthetic rotation test. They do not establish a speedup, language quality or the effect of a particular page eviction. The full comparison including `all`, image inference and interaction with tensor parallelism remains open.

### Reproduce a Muse comparison

The optional [two-GPU comparison](../tools/bench_muse_resident.py) uses the checkpoint hash pinned in [muse_throughput.py](../engine/tests/muse_glimmer/muse_throughput.py). Use a host with the two measured boards visible in NVML and CUDA. Check device identities before attributing memory use to a board. Set the three file paths to the model, image-capable engine and matching projector. Choose a new output folder for each comparison.

```powershell
python engine/tests/muse_glimmer/muse_throughput.py $model $exe prompts freeze
python engine/tests/muse_glimmer/muse_throughput.py $model $exe prompts history
python tools/bench_muse_resident.py $model $exe $mmproj prompts comparison
```

Add `--unified` to the last command for the unified executable. Inspect `summary.json` alongside the generated ID files and native logs. The JSON uses a zero-based first difference. Missing or extra IDs count as mismatches. A single policy has no reference comparison, so its comparison fields are null. The script reports minimum, median and maximum speeds, excluding the warm-up job. NVML observes each entire board at a target interval of 10 ms, so a short peak can go unobserved. The synthetic wrap and rotation prompts test page transitions. They are excluded from language quality claims.

## Separate local backend for Qwen

BasinKV is an experimental local backend for compatible Qwen3.6-class MoE GGUFs. It uses a bounded GPU cache for full-attention history, restores selected blocks from an INT8 cache in system RAM and leaves the recurrent layers to llama.cpp. The Windows profile uses CUDA SM120a, a single parallel slot and an FP16 GPU cache. The 2K–128K context setting must also fit the model and the machine. The 2,048-token hot cache and the overall context setting measure different things. The host reserves RAM for the full allowed history.

### Install and select the local backend

1. Download `BasinKV-0.1.1-windows-x64-sm120a.7z` from [Hakua 0.11.0](https://github.com/zapabob/Strata/releases/tag/v0.11.0). Compare its SHA-256 to the release list. Extract its `basinkv` folder into `%LOCALAPPDATA%\Strata\components\local-backends`, or into `local-backends` under your configured `STRATA_COMPONENTS_DIR`. Keep `runtime.json` alongside `llama-server.exe`.
2. In the desktop app, use **Use a local GGUF** and select the compatible model file. After checking the file, choose **Try with BasinKV**, then **Use this model**. The run screen selects BasinKV and FP16 K/V. For a previously imported model, you can select the same values in the run screen’s expert settings.
3. Leave GPU layers on **Automatic**, enable Flash Attention and set parallel slots to **1**. Select a context that fits the model and your available RAM, then load the model. Strata verifies the runtime package before launching it.
4. To return to your usual backend, set **llama-server backend** to **Automatic** and restore the cache precision for that backend before loading again.

The BasinKV package is separate from the CUDA engine and the Windows installer. Its verified source and payload are tied to this version of Hakua. The standard local backend remains the default. See the [release record](HAKUA_RELEASE.md) for what was exercised on Windows.

### Local backend source and build

The integration uses [BasinKV `267036b8`](https://github.com/zapabob/basinkv/tree/267036b8d1c9a1f5ba5521027b339f34114b0c03/integrations/llamacpp) and [llama.cpp `ca123ba7`](https://github.com/ggml-org/llama.cpp/tree/ca123ba76311290ec6ab041dd2058fed8d9f03d2). Use BasinKV’s `apply_llamacpp_wiring.py` to check and apply its patch at those revisions. Build the `llama-server` target with MSVC, Ninja and CUDA 13.5. Enable `GGML_CUDA` and `GGML_CUDA_GRAPHS`, disable `GGML_NATIVE` and `GGML_CUDA_NCCL` and set `CMAKE_CUDA_ARCHITECTURES=120a-real`. If the installed toolkit keeps the CCCL headers in a nested include folder, pass that path to the CUDA compiler. A toolkit missing `nvml.h` can use the NVML SDK header from the CUDA 13.3 toolkit. Stage the resulting server with [`package_basinkv.py`](../tools/packaging/package_basinkv.py) and supply the CUDA and MSVC redistributable directories via `--search`. The staging command prints the manifest digest used by Hakua.

Source licenses and runtime notices are included in the companion archive.
