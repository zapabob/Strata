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
