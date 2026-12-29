# Checking Hakua against two references

The production path uses C11 for packed rows, C++20 for shape checks and
dispatch, and CUDA 13.5 for GPU decoding and matrix–vector products.
Two separate checks help distinguish a compatibility change from a common
rounding error.

* A standalone executable exports CPU results from [Strata v0.2.45](https://github.com/Niko1221/Strata/tree/233fe3b3d56092434d36943ce7128b102cda3534).
  Its build reads pinned Git blobs into the build directory and checks each
  SHA-256, including the license. It never links the fork's decoder. A
  checkout must have that commit in its object database.
* The independent [FP64 reader](../FP64_AUDIT.md) interprets the packed
  coordinates. It shares fixed codebooks with the implementation. Agreement
  does not validate those codebooks independently.

## Run the comparison

Use an x64 MSVC developer command prompt with Ninja, CMake, Python and
CUDA 13.5. First complete the `top` sample collection in the FP64 audit.
Keep its directory as `%R%` and choose a fresh build folder. Run commands
from the repository root and stop on a nonzero status. The loops below
use interactive CMD syntax. Use `%%d` in a batch file.

```bat
set T=engine\tests\muse_glimmer
set A=%TEMP%\hakua-compare-020
set CUDA_DEVICE_ORDER=PCI_BUS_ID
cmake -S "%T%\strata_oracle" -B "%A%\official" -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build "%A%\official" --parallel 1
"%A%\official\strata_reference.exe" "%R%\windows.txt" "%R%\windows.bin" "%A%\official.bin"
cmake -S engine\src\universal_gguf -B "%A%\native" -G Ninja -DCMAKE_BUILD_TYPE=Release -DHAKUA_CUDA=ON -DBUILD_TESTING=ON -DHAKUA_COMPARE=ON
cmake --build "%A%\native" --parallel 1
ctest --test-dir "%A%\native" --output-on-failure
mkdir "%A%\results"
for %d in (0 1) do "%A%\native\hakua_compare.exe" %d "%R%\windows.txt" "%R%\windows.bin" "%A%\results\gpu%d.csv" "%A%\official.bin" "%A%\results\reference%d.csv" > "%A%\results\gpu%d.log"
python -B "%T%\fp64_samples_report.py" "%R%" --comparison "%A%\results"
for %d in (0 1) do python -B "%T%\strata_oracle\negative.py" "%A%\native\hakua_compare.exe" 233fe3b3d56092434d36943ce7128b102cda3534 --gpu %d
```

The comparison checks the source revision, row index, type, dimensions,
decoder set and original bytes. It rejects trailing and missing data.
The report counts each sample once, even if two official decoders handle it.
The group totals in `summary.json` overlap. A row labeled `unsupported`
has no official measurement. Keep both CSV files and the device log per GPU.

## Measured scope

| Check | Windows per GPU | Elements per GPU | Result |
| --- | ---: | ---: | --- |
| Hakua CPU and CUDA vs FP64, 37 types | 2,285 | 4,373,048 | Zero sampled decode error |
| Strata CPU vs Hakua, 26 types | 2,141 | 4,078,136 | Zero decoded-value mismatches |
| Without a matching Strata CPU path, 11 types | 144 | 294,912 | FP64 check only |

Both the RTX 3080 and the RTX 5060 Ti ran the same windows. The largest
absolute error in the test dot products was 0.00006103515625 on CPU and
0.0001220703125 on CUDA. All fell within the per-row rounding bound.
For Strata, the test computes a dot product from its decoded coordinates.
It does not measure an upstream GPU kernel. The sample checks cannot prove
equivalence of full layers, logits, generated IDs or speed.

For the next upstream merge, review the selected CPU entry points, commit
in `revision.cmake`, blob digests and supported decoder sets together.
Run both builds in new directories. Keep the official executable and its
output outside shipping targets and release archives.
