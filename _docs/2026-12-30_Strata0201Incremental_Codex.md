# Strata 0.20.1 incremental Windows qualification

## Scope and inputs

Retain the fork extensions in the three-way merge of upstream 0.2.47. Ship a single unsigned GUI and CLI distribution only after qualification. The integration review is in 2026-12-30_Strata0247Integration_Codex.md. The versioned engine input is adee72818f10c37900abb64c17e92e480f3dc7c1. The PC prompt CLAUDE-FABLE-5.md was absent. The PC AGENTS, MILSPEC and implementation gate remain applicable.

## Changes and evidence

- Product version, README variants and docs/HAKUA_RELEASE.md were updated with tools/bump_hakua_product_version.py and reviewed manually. `python -B tools/release_manifest.py --check` passed at version preparation.
- C:/Dev/inc247 holds local audit data. The existing r246f and r246q build trees retain the original source path. plan.cmd captured the previous graph. verify.py and verifyq.py compared candidate objects with members of the prior archives. graph.py verifies object and input hashes before treating 208 Flash and 165 Q4 objects as external inputs. See each geometry's reuse.json and incremental.ninja. This is an incremental build.
- changes.cmd f and changes8.cmd q run Ninja with 4 and 8 slots including gpucc_strata_check and gpuir_strata_helper. The GPUIR run strata-1798618783523493000 was checked with strata_gpuir.check_inputs and verify against the current terminal tree and Python reader. Both sm_86 and sm_120 passed for probe.gguf. This checks the GGUF helper only.
- Updated the staged Harness using patchStagedHarnessShell and patchStagedHarnessSessionLink. The restored shell input matched the original SHA-256. Saved both original files and the bundle manifest under inc247/old-harness. `node app/desktop/scripts/prepare-harness-bundle.mjs` verified all 15 patches. Host type checking passed before Vite started.

## Open verification and risks

Compiler failures recorded in inc247/f/changes.log and inc247/q/changes.log include q36_engine.cu, forward.cu and kv_cache.cu. Q4 diagnostics include cicc access violation and cl C1001 in generated fatbin C. Fault origin is unproven. Verify failed units independently, confirm inputs, link records, GPU scans, desktop tests, installed inventory and release archive checks before publication. Hardware stability remains unresolved.

## Qualification in progress

- Ran the public build with node app/host/scripts/build.mjs. The pinned public asset check and build passed. Vite warned about large chunks.
- Ran the Playwright scripts catalog-recovery.mjs and model-picker-both-sources.mjs followed by production-gui.mjs through C:/Dev/gui246.py. PASS for missing, null and restored catalogues with Muse visible, 8 of 8 picker checks and 2 of 2 production browser tests. Logs are in C:/Dev/inc247. This uses isolated settings and no live inference. It does not establish installed GUI health.
- stage-control.py built Control 0.20.1. The archive SHA-256 was a90317409578e95b08ebfb9cf0c0357a860053f1656c7cd565aa03607dc19da0. After backing up prior resources in inc247/old-control, the staged --check passed with Python 3.12.15, 29 models and 7 families.
- Additional Q4 failures included MSVC C1001 on generate.cpp and an invalid LLVM record on hy4.cu. inc247/replay.mjs checks the failure class, revalidates the graph and compares independent compilations of the affected units. inc247/finish.py requires matching evidence before attempting the incremental link. Each continuation waits on its original Ninja process. Results pending.

## Desktop and GPUCC follow-up through 31 December

- Used C:/Dev/d246 and cargo build --locked --release --features native-only,tauri/custom-protocol --jobs 4. The Windows shell compiled in 4m53s, with two unused functions for macOS and Linux. Restored tracked icons. Copied version 0.20.1 to the bundle input after saving 0.20.0 under inc247/previous-desktop.exe. Verified SHA-256 1c217325249afd47069c14122c8792bcbe1abff32886b5bff0f4047fff4fae94. This has not replaced the installed shell.
- Flash also reported failures on iq_kernels.cu, muse_glimmer_gpu.cu and hy4.cu. Two isolated GPUCC probes used tc246/bin/gpucc.exe and gpucc/build-win/gpucc.exe. See inc247/gpucc-direct and inc247/gpucc-parent for command arrays and logs. For each compiler the seven CUDA --device-only --ptx -arch=sm_120 inputs failed on template constructs. Native C++ -c stopped while parsing generate.cpp. No direct probe outputs entered the build. Existing GPUCC extraction and GPUIR integration remain active.
- Flash replay encountered another cicc access violation for iq_kernels.cu. resume.mjs preserves successful pass outputs, retries interrupted work individually and still requires image equality. No root cause or release qualification inferred from a successful retry alone.
