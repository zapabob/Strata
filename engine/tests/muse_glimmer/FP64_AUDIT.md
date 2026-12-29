# GGUF block audit

Use an x64 MSVC Developer Prompt and CUDA 13.5. Run from the repository root.
Use an empty scratch directory outside the source tree. The compiler reads
the project's own integer tables and checks their fingerprints. The
reference extracts each coordinate directly from the packed bytes.
No model is loaded into a generation engine by these commands.

```bat
set T=engine\tests\muse_glimmer
set B=%TEMP%\strata-fp64-audit
call "%T%\fp64_build.cmd" "%B%"
python -B "%T%\test_fp64_ranges.py"
python -B "%T%\fp64_ranges.py" "%B%\sample" --checker "%B%\preflight.exe" --fetch-headers --fetch-samples
for %d in (0 1) do "%B%\sampled.exe" %d "%B%\sample\windows.txt" "%B%\sample\windows.bin" "%B%\sample\gpu%d.csv" > "%B%\sample\gpu%d.log"
python -B "%T%\fp64_samples_report.py" "%B%\sample"
```

Check each return code. Use double percent signs in a batch file.
The two fetch options opt in to public HTTPS range reads of the pinned
files. Omit both to revalidate local headers and samples offline. Keep the
raw files private to the audit. Use `preflight.exe MODEL INVENTORY.csv` for
a complete local Dense Muse directory check. A remote header is accepted
only with an explicit whole-file length, an exact aligned data start and
a complete shard list.

The inventory covers every directory entry. Per model and type, the test
takes the first, middle and last tensors by file offset and up to three
non-overlapping windows of at most 2048 elements per tensor. A window can
cross a row inside a tensor. Each one gets a SHA-256 and an independent
CPU and GPU comparison. The dot test treats the window as one synthetic
row. It cannot predict full-model logits or quantify the original
quantization loss.

For the seven sampled types require equality to the correctly rounded
binary32 reference. BF16 and F32 are exactly representable. Products of a
half scale and these bounded integer codes fit the significand. Q4_K and
Q5_K may need rounding on the final subtraction. The CSV also records
inequality to the unrounded reference. Reject all non-finite outputs.
For the dot audit use the conservative sequential sum bound defined in
`fp64_samples.cpp`. Inspect `samples.json` at the reported window index
for the tensor, shard, starting block, byte count and fingerprint.
