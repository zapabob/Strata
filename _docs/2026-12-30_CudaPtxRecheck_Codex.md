# CUDA 13.5 generated PTX recheck, 2026-12-30

## Request, background and decision

R-BUILD-5 requires a clean five-job build of the integrated engine. In the
unreleased b79f attempt, ptxas died once and reported syntax errors in generated
compute_120 and compute_86 temporary PTX from qsa_decode_attn and native_mmvq.
Other builds compiled these sources. There is no confirmed hardware diagnosis.
The old release transaction cannot accept this result. Retain its diagnostics
and start a new build without carrying over any intermediates.

## Changes

* tools/build_hakua_engine.mjs recognizes a narrowly defined pair of CUDA
  diagnostics only on the first attempt, under the exact shared TEMP and TMP
  path, for an unfinished matching target. Compile it serially, keep the probe
  outside the linker input set, recompile through the normal build, and require
  identical complete embedded GPU images in both COFF objects. Recheck source,
  configuration, graph and earlier outputs. Keep the original failed log,
  serial log, object and image hashes. A repeated failure, a malformed object
  or an image mismatch blocks qualification.
* app/host/tests/build-hakua-engine.test.mjs covers the signature, negatives,
  mixed failures, truncation and a one-bit device payload change.

## Evidence and review

Ran node --test --test-reporter=tap app/host/tests/build-hakua-engine.test.mjs
(8 passed, no skips, guard81a.log) and git diff --check. A read-only classifier
check using the partial diagnostic text identified exactly two PTX probes and
one crash. COFF parsing on the two objects in each of b65f and b65q succeeded.
None of those objects enter the payload. The failed build is the review trigger.
Reject generic syntax retries and reuse of an old tree. No policy files changed.

## Remaining risk and next step

Matching images only cover the specific replayed objects. This cannot establish
machine stability. Run fresh native builds, check both receipts, test the
installed executable and compare installation hashes before publication.

## Single-architecture CUDA 13.5 units

The b81f attempt reported an invalid .f30 modifier and instruction type on
one line of sm120_backend.ptx. The target has no compute suffix. A second
observed diagnostic pair names an operand type and symbol. The source did
not contain the reported modifier. Do not assume a cause.

The classifier now checks consecutive diagnostics on one matching temporary,
including the single-target naming convention. It still requires a completed
serial probe plus identical image comparison on the independently compiled
object before qualification. Mixed targets, different temporary IDs, unlisted
diagnostics, wrong architectures and incomplete aborts are rejected. Existing
work is not imported. The b81f directory remains available for diagnosis.
Run node --test app/host/tests/build-hakua-engine.test.mjs and examine the
candidate's build record before installation. This update changes the
builder and its tests, leaving the engine tree unchanged.

## Host compiler diagnostics

A later first pass in b83f stopped qualifying when CL reported C1001 in its
own zmmintrin.h and nvcc recorded an access violation. Keep the failed
attempt for diagnosis. For CUDA objects only, require the selected VC
toolchain's direct include directory, the internal error and matching host
process failure in order, no extra errors, a fresh serial replay and the same
embedded GPU image check. A failed source compilation or an unexplained
host exit still blocks the release. The full builder suite tests the
positive and negative cases. Do not reuse any failed build directory.
