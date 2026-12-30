# Strata 0.20.1 qualification, 31 December

## Purpose and constraints

Continue the incremental build recorded in 2026-12-30_Strata0201Incremental_Codex.md. Keep independent evidence for Flash and Q4, install the verified app and CLI together, and distribute the unsigned package. The canonical PC prompt is still missing. The PC AGENTS, implementation gate and project checks remain in effect.

## Changes

- README.md and README.ja.md now lead with the current distribution and catalogue recovery. The 0.20.0-only scripts and hash are retained at the end. Launch planning caches individual lookups rather than a complete settings snapshot.
- Local C:/Dev/inc247/qcheck.mjs rechecks the exact Q4 PTX failure on iq_kernels.compute_120.ptx at line 140623. The diagnostic included an invalid or instruction and unknown register. No generated PTX was edited. Both independently generated images must agree.
- The first Flash resume check counted the successful retry objects in the original attempt. resume.mjs now distinguishes the start of the retry via its first Ninja history row and cross-checks the three completed outputs against pass-0.log. The original history remains intact. Only the outstanding iq_kernels.cu unit was dispatched in pass-0-retry-1 for each geometry.

## Verification

- Ran verifyHost, verifyWindowsCards and qualifyPackagedHost with the staged resources. C:/Dev/inc247/host-smoke.log records host 0.20.1, health response, lock ownership, refusal of second launch and clean shutdown. No inference backend was present in this test.
- python -B -m unittest discover -s tools/release -p "test_*gate.py" ran 49 tests with one skip and no failures. See C:/Dev/inc247/release-tests.log. These checks use fixtures.
- git diff --check and python -B tools/release_manifest.py --check passed.

## Remaining risks and next action

The GPU compiler failures have no confirmed root cause. Both variants failed while compiling iq_kernels.cu. Its new Q4-only device state prevents sharing the two objects. Continue with independent comparison, version and geometry probes, runtime checks and delivery qualification before any installation or publication.

## Incremental recovery

Flash used the new objects from the successful pass. The device images for q36_engine, iq_kernels, muse_glimmer_gpu and hy4 matched independently compiled images in the prior linked libraries. The prior component manifest and library member SHA-256 checks are recorded in inc247/f/replay/archived.json. Only q36_engine also passed two new compilations at this point. The Flash link was not reached. Additional CUDA compiler crashes occurred in DSV41, NCX, Q38 and Inkling.

Q4 compiler trials included parallel compilation and --Ofc=min on iq_kernels. Both failed. After the sm_120 compiler crashed, the sibling sm_86 compiler for that failed trial was stopped. Independent dry-run recipes now separate CUDA compilation and assembly by architecture, retaining successful intermediate hashes. The fast-compile trial is excluded from the candidate.

After interruption Windows reported two unexpected shutdowns (System events 41 and 6008), one bugcheck value 26 decimal. The last boot at 01:48:45 preceded recovery. The 5060 Ti enumerated successfully and the 3080 reported Windows device code 43. These observations do not establish fault origin. No pre-interruption compilation processes remained.

Rechecked both graphs with python -B inc247/graph.py f q. All 373 external objects and their recorded inputs passed. All 23 completed intermediate records matched their output hashes. The two Flash Inkling sm_120 PTX hashes agreed. Git connectivity and release manifest checks passed. Ninja dry runs found 20 of 25 Flash and 75 of 103 Q4 remaining targets outstanding, separate from the isolated CUDA units. inc247/postboot.cmd resumed those targets with one job per geometry to limit load. Logs are in inc247/{f,q}/remaining/postboot.log. No binary is qualified by these recovery checks alone.

## Device recovery without reboot

The RTX 3080 remained at Code 43 after a device restart, disable and enable, removal and rescan, and restart of the dedicated downstream port. Verified that port had only the NVIDIA 3080 and its audio controller. Both installed driver signatures were valid. With user approval reapplied the signed NVIDIA 610.88 nv_dispi.inf through DiInstallDriverW with the reboot output supplied. Both GPUs moved to oem17.inf. Windows reported success and no reboot requirement. Cycling the dedicated PCIe port did not clear CM_PROB_FAILED_POST_START. At 02:09, cuInit and cuDeviceGetCount succeeded but returned only the RTX 5060 Ti. LastBootUpTime stayed 01:48:45. Dual-GPU runtime qualification is unavailable. No signature or reboot policy was changed.

## Isolated comparison at 02:22 JST

Confirmed upstream v0.2.47 still resolves to 03bfd7fa6b43cb5cde8f060b01ffb526eda0d7b3. Driver status was rechecked without a second install. Both devices report signed oem17.inf, only 5060 Ti is enumerated by CUDA. No machine restart was requested or performed.

Local C:/Dev/inc247 helpers compare247.cmd and compare247.py isolate comparison outputs and PDBs for three Flash and four Q4 objects. validate247.py verifies stage files, logs and embedded payloads. python -B inc247/delivery247.py f checked 208 reuse inputs against 635 project files and eight CUDA comparisons. Both independently generated Flash Inkling objects embed fatbin f84c98bb9090c904f2e5e0ec604bec1ef42c40b1ed64e159cf3356596d9f710a. Checked each of sm_86, sm_120 and sm_120a. No link or install at this checkpoint.

Q4 generate.cpp BigObj comparison failed after timestamp normalisation. Preserved both originals and the mismatch in q/compare247/generate.cpp.json. Individual section differences involved debug sections and .chks64. Uninitialised BSS has no file payload. python -B inc247/coff247.py checked the code and data, BSS sizes, section flags, relocations including overflow counts, symbols and string table. Excluded timestamps, storage offsets, debug and checksum payloads and their section auxiliary records. Both resulting digests were 4901dcdba2be0b7735cdcd9edaa4d78baa1ea8c1e6b8370c789f574cc952276f. This is not a byte-identical object claim. CUDA comparisons check embedded images only. Keep the separate packaging, runtime and link checks. Local delivery247.py, link247.py and receipt247.mjs prepare those checks using the incremental graph, full optimisation and a separate LINKREPRO capture.

## Installation and comparison at 03:36 JST

- Both postboot Ninja runs finished with status 0. Serial CUDA checks for Inkling produced identical embedded fatbins in both configurations. Two Q4 iq_kernels builds agreed on sm_86 and sm_120 cubins and embedded fatbin e69abcf4ff40c49ec1a7ac4b43d8a575955e4ee5c57a2dae0c7c88346dabf696.
- Used inc247/preview247f.cmd, link247f.cmd, inspect247f.cmd and stage247f.cmd. Corrected a missing os import before the first link. Rechecked all inputs and reviewed 76 link inputs. Flash linked SHA-256 16bbe7d06be377ddb29b1a3adc49ad697d8d04163af2de654749f8333523e152. The GPUCC manifest check matched 2112 bytes, no GGML or llama.cpp symbols were found, and 14350 CUDA functions passed the MMQ scan. Flash component manifest ba1b2a8840b7e6047baa6c04da84244f46602601cbbbec4558fa0b9b34f8a3ed. Used install247.py and package_engine.py --verify for a new versioned component, preserving 0.20.0.
- First NSIS check rejected the UI receipt for Node 26.12.1. Verified the bundled 24.22.3 SHA against verify-release.mjs and ran app/host/scripts/build.mjs with the same approved asset receipt. All 112 asset digests matched. Repeated Playwright via python -B gui246.py with 2 of 2 passing. npm.cmd run tauri -- bundle --bundles nsis passed with the pinned Flash manifest, 194 digest checks and packaged Host checks. Restored original checkout icons. Saved previous installer separately.
- Backed up 28043 installed files and checked their SHA-256 inventory under C:/Dev/inc247/installed-before. Installed the new 129035807-byte NSIS package with /S /D=C:\Dev\test247\Strata. The only desktop byte changes relative to Cargo were the expected three bundle marker bytes UNK to NSS. Kept Cargo original and applied that marker on the comparison copy only. manual_windows_gate.py --build-stage compared the test installation and verified setup and portable ZIP. Application SHA256SUMS pin a390c3dad76659ae67643f0c379a9d95a8ba1a16b770974733fdf254849a5d00.
- First isolated self-test timed out on Control status (10060). Repeated with a fresh existing profile and passed 13/13. Used the same verified setup /S /D=C:\Dev\installed-0.17.0\Strata. Registry and shell reported 0.20.1. Installed shell SHA-256 94672646480720fd1516592f88a90f4da6a59aa30dab5cc170ad78c2521ca4da. Installed self-test passed all 13 steps, see C:/Dev/test247/actual-self.json. Bundled Control python -B strata.py --version reported 0.20.1 and Python 3.12.15.
- Q4 library creation stopped at LNK1106. checkobjects.py identified the string table ending 57 bytes past EOF in muse_glimmer_gpu.cu.obj. Preserved the invalid file and log in inc247/q/muse-repair. Two isolated Ninja builds using the actual Q4 compile edge produced valid extents and identical CUDA images b88b423542faad9dc726eb8ae8e6b8b88a62d475e02ad3c3cc7e3e5ab97513b2. Both geometries have the same GPUCC debug.obj with nine trailing bytes, distinct from the overrun. Root cause remains unresolved.
- Initial Muse protocol invocation rejected --family after --model. Corrected the local harness to supply --family first. python -B inc247/musecheck.py f used installed Flash, the local Muse-Glimmer 1.5 30B IQ4_XS model and 5060 Ti GPU 0. Compared with ppl246c/f.f32 using the same requests and targets. All 28 x 202048 logits were bit identical, mean and maximum KL 0, perplexity 45.6901709320558 for both. This small regression does not measure long-context throughput or TP2.

## Final Windows payloads

- The successful Q4 continuation used inc247/resume247q.cmd. Checked 165 reused objects and 464 project inputs, then linked the remaining 26 steps. Pinned 76 LINKREPRO inputs, verified families including q4_lite, checked 14919 CUDA functions and no GGML or llama.cpp symbol. Q4 executable 1793c7100d8a86538ccb54b8d0ca8cfbc5d6995705ab8c640a89c7b2c49bd191. Component manifest 7a46c60c297ac98d930dad41e7cb090b3e5aa277719dfbe01247a38faaa1623a. Verified package and installed to the versioned Q4 Lite engine folder. python -B inc247/musecheck.py q reproduced all reference logits with PPL 45.6901709320558 and maximum KL zero. Both runs used only RTX 5060 Ti.
- manual_windows_gate.py --build-all-in-one with the frozen application and two engine pins assembled and verified C:/Dev/aiostage247. Final distribution in C:/Dev/release247 includes setup, portable ZIP, 1249426715-byte combined ZIP and SHA256SUMS. First final gate correctly stopped for the absent frozen checksum file. Copied the independently pinned receipt into docs/data/hakua-v0.20.1.SHA256SUMS. python -B tools/release/manual_windows_gate.py C:/Dev/release247 --manifest docs/data/release.json --tag v0.20.1 --sums-sha256 47644d88d7075ecfaeeff7b6773dfbf1f56058b3b3f045aea7f95ff00be84d46 passed. tools/release_manifest.py --check also passed.
- Updated both primary READMEs, docs/HAKUA_RELEASE.md and release notes. Preserve unsigned manual distribution and existing user data. The old profile can still contain legacy root executables. Use versioned components. Regression checks provide no general proof of hardware health, all models, picture support or TP2. No claim of a working RTX 3080. Review remote asset digests before publishing. No updater signing.
