# Strata 0.21.0 Windows release qualification

## Scope, baseline and decisions

Preserve the fork and integrate upstream v0.2.48. See the three-way integration record for commit identities and the four registry reviews. git ls-remote upstream HEAD still resolves to the second parent of 3a8c4254a. No new goal or clean rebuild. The canonical CLAUDE-FABLE-5.md and self-review skill were unavailable. Applied the local AGENTS, implementation gate, security, MILSPECLLMOps and hakua-strata-upstream guidance. No PC reboot or new driver operation.

## Changes and evidence

- APP-01. Restored toml_edit 0.20.2 in app/desktop/src-tauri/Cargo.lock after the previous product version replacement also affected that library. Kept the dependency checksum and --locked --offline. cargo build --release --features native-only,tauri/custom-protocol --jobs 1 passed with two warnings. The Control package built from the corrected sources reports 29 models and 7 families. Matched hashes for serve/server.py and serve/nemochonk_kind.py. The sole NCX launch failure from an earlier 67-case run passed in the corrected six-test launch subset.
- GUI-01. The Edge run timed out. Re-ran the unchanged production-gui.mjs suite using pinned Playwright Chromium headless shell in isolated test directories. Both scenarios passed (inc248/e2e2.log).
- Q4-01. First wider test attempt used unittest without pytest and allowed discovery of the installed engine and actual Windows adapters. Updated terminal/tests/test_drafting_selector_q4.py and test_engine_component.py to isolate these inputs, verify supported and unsupported UMA, and check the fork download target. Offline pytest on six suites including selector, Q4 Lite, control, component detection and startup returned 110 passed, two skipped, four subtests passed (inc248/q4final.log).
- BUILD-01. Both parallel attempts hit internal failures in different compiler phases. Compared Git blobs from both parents. q4s_expert.cu matches both, loop_adapter.cu matches the fork, native_mmvq.cu and ncx_kernels.cu match upstream. No evidence sufficient to attribute crashes to the merge or diagnose hardware. The first Flash serial retry recovered three of four compilation failures. Interrupted processes verified absent before resuming. A separate byte-identical copy of build.ninja for Ninja dry runs avoids the unconditional VerifyGlobs check masking the plan. Actual builds use the original graph. inc248/next.py resumed 2 Flash and 20 Q4 compile actions plus linking with LINKREPRO, one and two jobs respectively. No full rebuild. GPUCC and GPUIR accelerate selected steps only.
- ROLLBACK-01. robocopy /J of installed-0.17.0/Strata and Python check_backup.py verified all 27,741 files with uncached hashes (inc248/backup.json). Keep inc248/rollback private. Do not publish local profiles.

## Review and remaining gates

Scope includes the eight README variants, release metadata and _docs/RELEASE_NOTES_v0.21.0.md. Version substitution errors require scoped lockfile checks. No relaxation of package or hash gates. Upstream issues 12531 and 12807 concern configure diagnostics and TP2 runtime performance respectively. Neither explains compilation failure. Native checks, local update and publication remain pending at this checkpoint.

## Consolidation after interruption

The Windows boot timestamp changed to 01:56:28. After confirming process exit, resumed one Flash and 17 Q4 compile actions. No hardware cause established. The first Flash executable failed cuobjdump -lelf. Isolated ling32_kernels.cu.obj and archived the bad output under inc248/f/invalid-elf. Relative to the recompiled sm_86 image, the original at offset 0x1d5088 contained 16 repeated bytes. Removing these for comparison only gave byte equality. The two sm_120 images were identical. Replayed original object, library and executable commands without byte patching. All 318 images enumerated in the intermediate Flash link.

Another workstream supplied the unified speculative control changes during that build. Treat those intermediate binaries as unqualified. Include the provided C99 control core, C++20 adapters and tests in a new source pin. Explicit STRATA_SPEC_GPUCC enables Win64 GPU compilation of the C core. Other builds retain the C compiler. The Python driver now reports synthetic coverage only and requires a zero failure count. Re-ran python -B tools/spec_acceptance_harness.py with verify-v025, C99 GPU 161.68 ms, unit and acceptance exit zero, max KLD 0.000627, max TVD 0.01275. These are synthetic tests, not model benchmarks. The in-engine changes record control outcomes. They do not make drafter weights interchangeable. Keep the other workstream's local log private.

## Sol-Attn2 and picture reader

The user requested an in-place upgrade with the official benchmark before publishing, then explicitly requested the picture reader. The local hakua-strata-upstream skill now records this order. The skill validator passed. The local canonical prompt and self-review skill were unavailable at initial preflight. Followed the stricter available baseline and reviewed the interrupted pipeline before resuming.

After the interruption, the previously staged metadata referred to a different link. At engine source 78850c57b, both Ninja dry runs found no pending compilation. Captured new MSVC /LINKREPRO inputs by relinking both executables and checked the 76 input files per link against the current graph. Checked all 319 Flash and 351 Q4 Lite CUDA images with cuobjdump, reusing matching SHA-256 disassembly results. Found 14,576 and 15,344 unique device function names respectively. Both tools/check_no_ggml.py byte checks passed. Route probes covered 14 and 15 families. The earlier intermediate links are excluded.

- Flash SHA-256 3a584b5735989f3beb9bd8baafc5d6f18de6203e1d533cbf3d688a1ee5e50714
- Q4 Lite SHA-256 f6da242f84fcad6aaf38e58cd852b3e5e3b04b980e65c5d9e64371bdb7249926

Built the additional reader using tools/packaging/build_vision_windows.bat cuda13 with VISION_ARCHS=86;120 and BUILD_JOBS=12. The py launcher was unavailable. Ran python -B tools/packaging/package_engine.py --stamp-vision on the completed build with --vision-archs "86;120". cuobjdump -lelf confirmed both SM targets. Staged strata-vision.exe and BUILD.json together before package_engine.py. Kept the stale-vision override off. The manual Windows gate pins both files by size and digest and rejects a missing half or substituted file. Retained compatibility with earlier packages without either member. Added negative tests to tools/release/test_manual_windows_gate.py. Ran python -B -m unittest test_manual_windows_gate in tools/release, 45 tests, one skipped, zero failures.

The installed Flash reader encoded a 128x128 PNG using a deterministic synthetic one-layer Qwen vision fixture. Checked SVE1 payloads separately from their five-word header. CPU and CUDA output cosine similarity was 0.9999946 across 2,048 values. This verifies image encoding only. The local Muse projector lacks the Qwen projector metadata, so Muse requires the built-in Glimmer path. No model weights or user images are redistributed.

## Mixed GGUF regression and incremental rebuild

Six CHiPS UD-IQ4_XS requests failed at type 21 during SM 86 prefill. The NCX and Glimmer libraries exported the same decorated nc_qtype_from_gguf symbol despite different type sets. Commit 148cba857 isolates Glimmer in glimmer_quant in nc_kernels.cuh, nc_kquant_kernels.cu and glimmer_tiles70.cu. The NVCC test engine/tests/glimmer_quant_identity.cu passed for type 21, row width and alignment, type 23 and NCX type 12. dumpbin /linkermember:1 confirmed separate symbols in the Flash link inputs.

Reused both Ninja trees. nvcc child processes failed with access violations under -j12 and -j2. Retained successful objects and finished with ninja -j1 strata.exe. The hardware cause remains unknown. Both dry runs reported no work. Each LINKREPRO review covered 76 inputs. Flash had 321 CUDA images and 14,732 unique function names, Q4 Lite had 353 and 15,500. check_no_ggml.py and the check_no_mmq.py rules passed. GPUCC compiled the speculative C core. The changed CUDA translation units used NVCC 13.5. The family probes covered 14 and 15 families respectively.

## Installed Flash benchmark

Ran tools/strata_bench.py --config <local config> --runs 1 twice with different models on the installed e454c26b54288958e4e5bd487d98803178214d1977bf08fcbc104ff658584e45 binary. Used 32,768 context, RTX 5060 Ti + RTX 3080, TP2 and Muse-Glimmer 1.5 30B Q4_K DFlash. Both results.json files under inc248/{iqfixed,cyberfixed}/official reported empty failures and skipped. Short-chat median decode, 4,071-token prefill (139 reused), 16,212-token prefill (none reused), agent median decode in tokens/s and short-chat draft acceptance were as follows.

- CHiPS UD-IQ4_XS — 35.9, 397.3, 399.9, 32.6 and 210/1253.
- Cyber Q4_K_M — 36.2, 400.2, 400.7, 27.5 and 210/1207.

These local runs overlap Q4 Lite compilation. No PPL, KLD, 131K or long-run accuracy claim follows from them. Retain both mixed model tests for future releases.

## Application payload checks

Rejected earlier NSIS candidates after independent digest comparisons detected mismatches in the corresponding source archive and then node.exe. Repacked using the verified desktop shell, Hakua icon and solid zlib. The final NSIS stream passed CRC and contained matching payload digests for all 27,724 portable members. The setup SHA-256 is bc6845f618b9a9c471d79da8840cff1e74522e11431d83a3fb41d5f4a043da53. Verified the installed application against the portable payload after restoring the source archive. The final repacked setup itself was checked by stream inspection, without another live installation.

## Final verification and handoff

Both live component updates passed package_engine.py --verify and repeated cached and uncached comparisons. Retained the previous engines locally. Flash and Q4 Lite manifest hashes are 634a0fc694c0a8c5e4e4945b9bb64bd20c154bec3ff0c6f51036895b737d2e05 and d1d3c44227eb234e14e40c5a3b0ee2a6a33aa23c702a76b552a80a41e28df360. Both include the CUDA vision executable and stamp.

Updated README.md, README.ja.md, _docs/RELEASE_NOTES_v0.21.0.md and docs/data/release.json. Built the combined package with tools/release/manual_windows_gate.py --build-all-in-one and froze docs/data/hakua-v0.21.0.SHA256SUMS (SHA-256 521a8ca8780c9ca35b90e6b19cdfeabeb2ece15b799fe5303e45218ceb531873). The same gate with --tag v0.21.0 --sums-sha256 and tools/release_manifest.py --check passed. Release assets are unsigned and do not include model weights. Check uploaded digests against the frozen receipt before publication.
