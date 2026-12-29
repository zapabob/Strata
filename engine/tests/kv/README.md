# Native resident KV checks

This is an experimental, opt-in sparse decode path. The default path is unchanged.
The [BasinKV design](https://zellige.ai/research/basinkv) and offline measurements
from BasinKV 0.1.1 provide the comparison point for the **all** policy. Strata
builds and runs independently. No downloaded executable or library is needed
for the built-in tests or for inference.

## What is bounded

Each full-attention layer uses 128 slots per KV head, each holding 16 rows.
Four keep the prefix, 12 keep recent pages including the open page, and 112
hold retrieved pages. The previous query selects up to eight incoming pages
per head. A late change of topic can miss the relevant page for the current
output. The abrupt-query test exhibits a dense value of 1, a sparse value
of 0 and recovery on the next step.

| Decode policy | GPU KV and selection storage | Work to rank page bounds | Host storage |
| --- | --- | --- | --- |
| `all` | Fixed FP16 slab + O(n) bounds and workspace | O(n) | O(n) INT8 rows and scales |
| `rotate256` | Fixed slab, workspace and probe budget | Up to 256 eligible pages per KV head | O(n) rows, scales and bounds |

Here n is history length with fixed heads, width, layers and one session.
Both paths are approximate. The word *all* concerns **page scores**. Only
resident rows contribute to the decode softmax. The rotating variant is a
Strata experiment with a different candidate set. It can delay retrieval for
multiple steps. Cold storage is reserved at context capacity. Dense causal
prompt attention reads prior tiles from quantized rows and the current tile
from its inputs, with quadratic total attention work. Whole-process VRAM,
wall-clock latency and accuracy do not follow from these bounds.

## Selecting an adapter

Use `strata --resident-kv-capabilities` for the policies linked to each
family. Omit the flag to use the normal engine. The native entry points accept
one policy per process, for a single committed session of 2,048 to 262,144
tokens. Unsupported families reject the request before loading a model.

* `strata --family muse-glimmer --glimmer-image --resident-kv rotate256`
  selects the image-capable 30B engine. The same option works on
  `strata-glimmer`. The adapter converts 128-dimensional global heads using
  zero padding and a query rescale. The sliding layers keep their original
  rotary positions. Select auto or FP16 global KV, no drafter, no QSA sidecar
  and an automatic prefill chunk or a chunk of up to 128 rows.
* `strata --family qwen35moe --resident-kv all` requires 256-dimensional
  attention heads, one GPU, text only and no MTP. Recurrent layers use
  their own state.

The two adapters disable graph replay and cross-request prefix reuse.
Their prefetch predicts **pages**, independently of token drafting.
A speculator would need to restore the page selection, cold history and
all other layer state on rejection. That combination is disabled.

## Reproduce

Configure a Release build of `engine` with `STRATA_BUILD_TESTS=ON`. The C17
test works on a CPU-only build. CUDA tests use C++20 and a CUDA build with the
device's architecture enabled. From the build directory on Windows run

```powershell
cmake --build . --target resident_ref_test resident_cuda_test
ctest -R '^resident_(ref|cuda)_test$' --output-on-failure
.\resident_cuda_test.exe 0
.\resident_cuda_test.exe 0 --sweep
.\resident_cuda_test.exe 0 --window
```

Use a different device ordinal for the second card. The two sweeps report
logical payload bytes and the allocator's device arena. They exercise one
synthetic layer and do not measure physical PCIe traffic or model tokens/s.
Exit 77 means no CUDA device was available.

The optional second argument can instead point at a directory of independently
captured binary observations. The case table and file names are in
`resident_cuda_test.cpp`, with deterministic inputs in `resident_data.hpp`.
The test requires exact extents, mappings, ranks, valid INT8 codes, scales and
resident FP16 bits. The absolute limits of 6e-5 for scores and 3e-5 for attention
allow for FP32 reduction order on the bounded fixtures. The C17 stable FP64
softmax compares the **same selected rows** or causal prompt tiles. Passing
this check establishes neither dense equivalence nor a quality guarantee
on a real checkpoint.
