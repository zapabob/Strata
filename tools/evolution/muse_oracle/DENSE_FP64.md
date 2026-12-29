# Muse Dense FP64 comparison

This optional Windows research tool checks a local 52-layer Muse-Glimmer Dense GGUF. It reads the stored weights in bounded tiles and evaluates an independent double-precision graph. The reference measures arithmetic differences on the **stored quantized values**. It cannot recover the original training weights. For the wider set of formats, split GGUFs and the HF sampling protocol see [the block audit](../../../engine/tests/muse_glimmer/FP64_AUDIT.md).

## Inputs

Use the CUDA 13.5 toolkit, the x64 Visual Studio developer shell, Python 3.12, an existing Strata CUDA build for SM 86 and 120, and an empty output location on a local drive. The collector selects GPUs in PCI order. Check both GPU identities in the resulting manifest. It runs the text research handler of the unified engine. The desktop image path, speculative decoding and long-context speed are separate measurements.

Build from the root of the same checkout as the engine. Set `$native` to the CMake build directory and `$work` to an existing private directory. Use an absolute path for each artifact.

```powershell
$tools = (Resolve-Path tools/evolution/muse_oracle).Path
$env:Path = "$env:CUDA_PATH/bin/x64;$env:Path"
& "$tools/fp64_dense_build.cmd" "$work/reference"
if ($LASTEXITCODE) { throw "reference build" }
cl.exe /nologo /EHsc /MT /std:c++20 /utf-8 /O2 /fp:precise /DNDEBUG /DNOMINMAX /DSTRATA_QUANT_NO_GGML=1 /Iengine/include /Iengine/src/muse_glimmer "$tools/strata_trace.cpp" "/Fe$work/strata_trace.exe" "/Fo$work/strata_trace.obj" /link "$native/strata_quant.lib" /STACK:33554432
if ($LASTEXITCODE) { throw "CPU trace build" }
python -B -m pytest -q -p no:cacheprovider "$tools/test_collect_dense.py"
if ($LASTEXITCODE) { throw "collector tests" }
foreach ($gpu in 0,1) {
    $env:CUDA_DEVICE_ORDER = "PCI_BUS_ID"
    & "$work/reference/fp64_dense.exe" --self-test $gpu
    if ($LASTEXITCODE) { throw "device test" }
}
```

## Collect and compare

Obtain the model and three executable SHA-256 values independently, for example from a reviewed build record. Use `$engine` for the packaged unified `strata.exe`. Do not use the desktop shell or the standalone image engine. Keep these files, the collector and the device configuration unchanged between phases. Keep the raw report private. It contains local paths and GPU identifiers.

```powershell
$inputs = @(
    "--run", "$work/traces",
    "--model", $model, "--model-sha256", $modelHash,
    "--engine", $engine, "--engine-sha256", $engineHash,
    "--cpu", "$work/strata_trace.exe", "--cpu-sha256", $cpuHash,
    "--oracle", "$work/reference/fp64_dense.exe", "--oracle-sha256", $oracleHash
)
python -B "$tools/collect_dense.py" collect @inputs
if ($LASTEXITCODE) { throw "collection" }
# Save the manifest_sha256 printed by collect as $traceHash before the next command.
python -B "$tools/collect_dense.py" audit @inputs --out "$work/report" --manifest-sha256 $traceHash
```

Both phases require a new output directory. The default prompt is IDs 11, 22, 33. Each device decodes four greedy tokens with tracing disabled. The teacher sequence appends GPU 0's first three generated IDs to this prompt. CPU and reference runs reuse causal rows only while their own prefix matches and recompute after divergence. The collector checks the model before and after each process and closes every model handle before launching that process.

## Interpretation

- Each `oracle0` and `oracle1` directory compares the same three traces against a reference computed on the corresponding GPU. Inspect `summary.txt`, `layer_totals.csv`, `layers.csv`, `logits.csv` and `greedy.csv`. Position and coordinate indices start at zero. A first difference of −1 means all compared IDs matched.
- Local error uses the observed input to one layer and recomputes its causal history. Cumulative error propagates the independent residual from the embedding. Without a CUDA embedding dump the first local measurement includes the embedding and layer 0. Teacher tracing disables some fused operations. Free generation is measured separately.
- Exit 0 means matching teacher Top-1 and generated IDs across completed comparisons. Exit 3 records a completed discrepancy. Exit 2 indicates invalid inputs or an incomplete measurement. Require the final `audit.json` and each `COMPLETE` marker. Inspect numerical error even on exit 0.
- This experiment uses a fixed generation count and records the first EOS. It makes no claim about natural stopping, untested prompts or speed. It supports one Dense file with the matrix and norm formats checked by the tool. The CPU and GPU synthetic tests do not require a checkpoint.
