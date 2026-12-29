# Independent GGUF block audit

The reference reads the original coordinates from packed GGUF bytes in C++20.
It never calls the production C11 or CUDA decoder. Fixed numerical tables are
shared inputs. Their lengths and SHA-256 digests are checked before the build.
This test covers the stored weights, including their scales. Recovering the
values before quantization is outside its scope.

## Reproduce

Start an x64 MSVC Developer Prompt with CUDA 13.5 and Python 3.12. Use a new
scratch directory outside the repository. The first two commands compile the
CPU and GPU paths and exercise known values and invalid inputs. Run the
following at the repository root and check each exit code. In a batch file,
write `%%d` for each `%d`.

```bat
set T=engine\tests\muse_glimmer
set B=%TEMP%\strata-fp64-audit
set CUDA_DEVICE_ORDER=PCI_BUS_ID
call "%T%\fp64_build.cmd" "%B%"
python -B "%T%\test_fp64_ranges.py"
python -B "%T%\fp64_synthetic.py" "%B%\synthetic"
for %d in (0 1) do "%B%\sampled.exe" %d "%B%\synthetic\windows.txt" "%B%\synthetic\windows.bin" "%B%\synthetic\gpu%d.csv" > "%B%\synthetic\gpu%d.log"
```

The commands below opt into public HTTPS range reads. Run them only for an
audit. They download directories and selected tensor blocks, execute no
remote code and do not launch inference.

```bat
set R=%B%\top
python -B "%T%\fp64_ranges.py" "%R%" --profile top --checker "%B%\preflight.exe" --fetch-headers --fetch-samples
for %d in (0 1) do "%B%\sampled.exe" %d "%R%\windows.txt" "%R%\windows.bin" "%R%\gpu%d.csv" > "%R%\gpu%d.log"
python -B "%T%\fp64_samples_report.py" "%R%"
```

Omit both fetch options to validate a completed audit offline. Use
`--inventory-only` with the checker to stop after the directory scan. The
original `--profile six` is still the default, with its own output directory.
Use `preflight.exe MODEL INVENTORY.csv` for a local Dense Muse directory check.
The `top` profile pins the source manifest, ordered selections and packed
bytes. Re-running with `--fetch-samples` after an interruption reuses verified
ranges. Preserve an invalid cache entry for diagnosis outside the cache
before retrying. A changed reference requires separate review.

## Selection and interpretation

The [48 configurations](fp64_hf_top.json) include the six original cases.
On 2026-12-29 JST the public [Hugging Face Hub](https://huggingface.co/docs/hub/en/gguf)
was queried for GGUF repositories matching each of `uncensored`, `abliterated`
and `heretic`, ordered by downloads. The first 100 per search yielded 250
distinct repositories. The snapshot includes all of the first ten in their
combined ranking. A [download count](https://huggingface.co/docs/hub/main/en/models-download-stats)
belongs to the repository. It cannot establish the popularity of an individual
file or its quality. Multiple quantizations may share a rank. Additional
families, format samples and three controls are labeled separately. The Maple
samples serve only to test block formats.

For each of the 69 files the checker validates file bounds, type, dimensions,
alignment, block counts and the shard-local data start. It checks the shard
sequence and total tensor count across the directory. A metadata-only first
shard is accepted only in a complete split model. HTTP 206, exact byte range,
length and file size are required. Each model and type contributes the first,
middle and last distinct tensors by file offset. Up to three disjoint windows
per tensor contain at most 2,048 elements each. The dot test treats each window
as a single synthetic row, even when it spans rows. The selected stored
coordinates do not include model-specific activation transforms. A model
may still need a dedicated architecture, tokenizer or transform.

The audit rejects invalid scales before launching a kernel. The NVFP4
scale must be an unsigned finite E4M3 code in 0..126. MXFP4 code 255 is
reserved. Signed F8_E4M3 coordinates are checked separately. These tests
do not scan the unsampled values of the entire model for invalid scales.

Require finite CPU and CUDA results and equality to the correctly rounded
binary32 reference for every storage type. Retain all unrounded residuals.
The half path must match round-to-nearest-even after binary32 conversion.
For a length `n` dot product with `u = 2^-24`, the conservative absolute
limit is `((n+2)u / (1-(n+2)u)) sum(abs(w_i*x_i)) + (n+2) 2^-149`.
It covers final weight rounding, multiplication and sequential addition,
with slack for subnormal rounding. See [the comparison](fp64_samples.cpp).
This does not test full-model logits, token parity or throughput.

## Measured on 2026-12-29

The 42 repositories cover 18 architecture identifiers, 12 split configurations,
40,325 directory entries and all 281 model/type pairs. Of the listed tensors,
763 were sampled in 2,285 windows. The unique header bodies total 512,100,704
bytes and the tensor bodies 5,261,258 bytes. These sizes exclude retries,
HTTP overhead and earlier discovery requests. The packed sample SHA-256 is
`dd7e90db41e4da092dcfd7905c2a37cd19bc5a88890e7cefcd039cbc023fe5ef`.

| Production path | Elements | Decode max / RMSE | Nonfinite | Dot max abs | Dot RMSE | Outside limit |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| x64 AVX2 + FMA + F16C | 4,373,048 | 0 / 0 | 0 | 6.10352e-5 | 1.33178e-6 | 0 |
| GPU 0, RTX 3080, sm_86 | 4,373,048 | 0 / 0 | 0 | 1.22070e-4 | 2.89374e-6 | 0 |
| GPU 1, RTX 5060 Ti, sm_120 | 4,373,048 | 0 / 0 | 0 | 1.22070e-4 | 2.89374e-6 | 0 |

The [per-type measurements](fp64_top_results.csv) are exported by the report
as `types.csv`. The largest GPU dot error occurred at zero-based window 1395,
`per_layer_token_embd.weight` in the second file of manifest entry 29,
type `F8_E4M3`. Find tensor, shard, starting block and fingerprint in
`samples.json` using the window number. Each GPU also passed the half
conversion check. The extra host paths covered 4,071,992 Glimmer coordinates
and 6,144 Hy4 coordinates. The separate synthetic set covered 111 windows
and 97,168 elements per GPU. NVCC 13.5.79 and headers 13050 were used.
The measured CUDA driver and runtime API queries both returned 13030.
