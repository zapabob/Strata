# Review builds, optional installation, and the finite-KV value-skip contract

## Scope and validation status

`deploy_strata_v01110.ps1` now prepares a local review build by default. It does
not check out or pull `main`, bump product versions, write release claims,
commit, tag, push, or call `gh`. `-SkipPush` remains accepted for compatibility
and prints a warning that publishing is always disabled. Publication is a
separate, manually reviewed operation after the repository's release gates.

The supplied source package is partial: it does not contain the complete CMake
project, all included headers, or a verified CUDA configuration. The script
therefore requires explicit `ConfigureArguments`; it does not guess generator,
compiler, CUDA toolkit, GPU architecture, geometry, or dependency settings.
Use the complete repository and its known successful configure command.

The Windows harness is supplied for execution on Windows PowerShell 5.1.
PowerShell, the complete engine build, and CUDA hardware were unavailable in
the repair environment; no Windows runtime, full CUDA compilation, graph
replay, installation, or release success is claimed by this change. The host
arithmetic test below only establishes the IEEE counterexamples.

## Build sequence

1. Keep the patch outside a clean full Git checkout. Choose a local base revision
   matching the patch. The script resolves that revision to a commit and never
   fetches or pulls. A dirty checkout is rejected rather than silently ignoring
   local modifications.
2. From the developer shell required by the full repository, construct a
   PowerShell string array with the exact previously reviewed CMake configuration
   arguments. Each command-line token is a separate array element. Include all
   required generator, compiler, CUDA, architecture, geometry and dependency
   options. A reviewed CMake initial-cache file may be passed with `-C`; do not
   copy an old `CMakeCache.txt` wholesale into the new build.
3. Invoke the script with that array. `SourceSubdir` defaults to `engine`; use
   `.` if the verified project entry point is the repository root. `RunDir` and
   `BuildDir` must not exist. The default build directory is `<RunDir>/build`.
   `BuiltExeRelativePath` defaults to `strata.exe`; for a multi-configuration
   generator use the actual output such as `Release/strata.exe`.

```powershell
# $configureArguments must already contain the complete reviewed configuration
# from the repository's successful build instructions; no configuration is
# inferred from H:\Strata\build or from this partial patch package.
$build = @{
    RepoDir = 'H:\Strata\repo'
    PatchFile = 'H:\review\hyper-photon-fix.patch'
    ConfigureArguments = $configureArguments
    BaseRef = 'HEAD'
    SourceSubdir = 'engine'
    RunDir = 'H:\review\hyper-photon-run-01'  # must be a new path
    Configuration = 'Release'
    BuiltExeRelativePath = 'strata.exe'     # set the real generator output path
}
.\deploy_strata_v01110.ps1 @build
```

The accepted configure options are `-G`, `-A`, `-T`, `-D`, `-U`, `-C`,
`--toolchain`, `--install-prefix`, and the diagnostic flags listed in
`Assert-ConfigureArguments`. `-S`, `-B`, presets, positional source paths,
script mode, and build/install modes cannot override the isolated paths. This
small allowlist may require translating a preset into explicit reviewed flags.
Toolchain or initial-cache paths should be absolute. Do not add unsupported
options by removing the source validation.

The former `-BuildDir` reuse behavior is intentionally removed: even an existing
empty directory is rejected. The former `-Version` parameter is also removed;
version edits and release metadata belong to the separately reviewed release.

The script creates a fresh detached Git worktree and stores a per-run input
patch copy for this run. It checks `git apply --check --index` before applying
that copy with `--index`. It then configures a fresh build and verifies both
`CMAKE_HOME_DIRECTORY` and `CMAKE_CACHEFILE_DIR` against the selected isolated
source and build directories. Every Git/CMake command must return native exit
code zero. An executable left by configuration is rejected before the build;
an executable left by a failing build is never installed. After a successful
build, the expected nonempty executable is hashed with SHA-256.

`review-report.json` records the base commit, copied patch hash, source/build
paths, configuration arguments, patch summary, output hash and byte count.
Its `built-for-review` status means that the build completed; it is not a test,
numerical equivalence, performance, or release qualification result. The
worktree and output are retained for inspection, including on a later failure.
Failures before creating the run directory have no report file.

Review the staged patch with `git -C <reported-worktree> diff --cached` and run
the full repository's relevant tests. A worktree that depends on submodules
may require additional manual preparation; the script never fetches missing
dependencies automatically. Failed runs can be inspected and completed
manually, or a new run can be started after correcting the prerequisites.

## Optional installation

Installation requires `-Install` plus one exact existing binary destination,
one exact existing manifest, and two JSON pointers naming the existing
SHA-256 and byte-size fields for that binary. It does not enumerate or update
every CUDA component. Stop the consuming application before a deliberate
installation. The script does not stop applications or services itself.

For an **example schema only** containing
`{"files":[{"sha256":"...","bytes":123}]}`, the pointers are
`/files/0/sha256` and `/files/0/bytes`. Use the actual component's schema. The
selected existing digest and byte count must already match the existing
target binary; otherwise the script refuses installation. A manifest describing
an archive, a signed manifest, or a different schema needs its own maintained
installer; this script cannot infer or regenerate signatures.

```powershell
# This is an explicit installation request, separate from a default review run.
# Use a NEW RunDir. Do not run until the build, tests and actual mapping are reviewed.
$build.RunDir = 'H:\review\hyper-photon-run-02'
$build.Install = $true
$build.InstallTarget = 'C:\path\to\one-component\strata.exe'
$build.ManifestFile = 'C:\path\to\one-component\manifest.json'
$build.ManifestSha256Pointer = '/files/0/sha256'  # example; verify actual schema
$build.ManifestSizePointer = '/files/0/bytes'    # example; verify actual schema
.\deploy_strata_v01110.ps1 @build
```

Binary and manifest are staged, checked, and backed up using UTC timestamp plus
GUID names. Existing backup/staging files are never overwritten. The manifest
is updated with the new digest and byte count, then both installed files are
verified. Each replacement is atomic on a filesystem supporting
`File.Replace`; the two-file update as a pair is not atomic. If either replacement
or final verification fails, the script attempts to restore both changed files
and reports any rollback error together with backup paths. Power loss or a
failed rollback can require manual recovery from those backups. Manifest JSON
formatting is normalized by PowerShell serialization.

## Windows failure-injection harness

From a fresh Windows PowerShell 5.1 process, run:

```powershell
powershell.exe -NoProfile -File .\tests\hyper_photon\deploy_failure_injection.ps1
```

The standalone harness needs no Pester module. `git` and `cmake` are command
doubles; it creates only temporary fake repository/component directories. It
checks default build-only behavior, redundant `-SkipPush`, explicit install,
native failures resolving a revision, adding a worktree, checking/applying a
patch, configuring, and building. A failing build deliberately leaves an
executable. Additional cases cover a preexisting build directory/executable,
a configure-time executable, a wrong-source CMake cache, missing CMakeLists or
output, source/output path redirection, dirty input, incorrect manifest mapping,
and rollback when the manifest is locked during the second replacement.

No Windows pass count should be reported until this harness has actually run
on the target PowerShell/runtime. It uses command doubles, so even a successful
harness does not prove the complete engine builds or runs on the target GPUs.

## Value-skip arithmetic contract

Default builds of `qsa_decode_attn.cu` preserve each resident cell's original
value FMA, including a zero probability multiplied by `Inf` or `NaN`. Skipping
that operation changes a NaN result into the previous accumulator. The original
score, softmax, value FMA expressions, accumulation order, public API, launch
signatures, and nonresident-cell masking are unchanged by this repair.

Only a CUDA build explicitly defining the compiler macro
`STRATA_ATTN_FINITE_KV_VALUE_SKIP=1` enables the uniform 64-bit skip mask in the
generic and pre75/Daily bodies. This is a **compiler definition**, not a new
validated CMake option or a runtime environment variable. Add it through the
full repository's existing compile-definition mechanism only after validating
the input contract. No new CMake project setting is claimed by this package.
The INT8 v3 specialization retains its existing unskipped value loop; HIP also
retains the baseline behavior. Slot/row variants using the generic or pre75
body follow the same compile-time choice.

The opt-in contract requires finite decoded K and V entries, including values
produced from quantized codes and scales; finite stored integers alone are not
enough. Invalid/nonfinite values in zero-weight cells will no longer propagate.
The activity condition is `weight != 0.0f` across all heads, so positive,
negative or NaN probabilities remain active; no positive threshold is used.
Finite K/V does **not** make the optimization generally IEEE/bitwise equivalent:
omitting a zero FMA can retain `-0.0` where the baseline produces `+0.0`. Do not
use this opt-in if signed-zero identity or propagation of arbitrary invalid
inputs is part of the required contract. No NaN payload equivalence is claimed.

The mask is computed on the device for each launch. Its policy is compiled into
the kernel, so CUDA Graph capture/replay has no environment reads, host mask
updates, synchronization, or extra allocation introduced by this change.
Actual graph execution and performance still require CUDA testing.

The host-only counterexamples can be checked separately:

```sh
g++ -std=c++17 -O2 -Wall -Wextra -pedantic -fno-fast-math \
  tests/hyper_photon/deploy_value_skip_ieee.cpp -o /tmp/deploy_value_skip_ieee
/tmp/deploy_value_skip_ieee
```

This test directly evaluates IEEE FMA boundary cases, including zero times
`Inf`/`NaN`, a NaN probability, and the sign of a zero accumulator. It does not
compile or execute the CUDA kernels and is not a substitute for GPU parity.
