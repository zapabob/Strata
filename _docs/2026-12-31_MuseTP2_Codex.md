# Windows Muse TP2 and upstream review, 2026-12-31

## Request and scope
Restore FFN TP2 with DFlash on 3080 + 5060 Ti, retain fork changes and check all shipped Windows CUDA engine selectors. Followed the common engineering gate, hakua-strata-upstream, C++ and release verification rules. Canonical CLAUDE-FABLE-5.md and self-review skill absent. No system restart. No model downloads.

## Diagnosis and change
The original mapped transport blocked a 142-token startup request for minutes. Reversing device order moved the busy GPU. The old TP2 planner always used mapped signalling even with the mapped fallback off. The peer independently predicted Q8 validity while the owner checked actual state. These are risks, not a trace proving one particular driver failure.
Windows Glimmer now submits FFN operations from one host path, with portable pinned input and result buffers, CUDA events between devices, actual Q8 state shared by both halves, FP32 reduction and ordered layer handoff. The other GPU still computes its FFN slice. Independent per-GPU graph replay cannot express this submission order and is disabled for this route. Full TP, resident and layer-only routes retain their existing decisions. The separate Muse research channel does not call this transport.

## Source and test evidence
- engine/src/glimmer/glimmer_engine.cu, glimmer_planner.hpp and tests/glimmer_protocol_tests.cpp. cl /std:c++20 via C:/Dev/load201/unit.cmd, all host protocol tests passed.
- C:/Dev/load201/build.cmd compiles glimmer_engine.cu via CUDA 13.5 for sm_86 and sm_120 and relinks against the v0.20.1 link inputs. pre.cmd compared both preprocessing outputs for Flash and Q4, equal hashes per architecture. q/build.cmd linked the same object with Q4 libraries.
- Installed Control runtime start with isolated muse-tp201, context 131072, chunk 4096, DFlash, FFN 53/25, 51-layer cut. Readiness generated one token in about 1 s. Chat requests 153/753/153 input tokens returned 42/57/42, 104 generated tokens each at 58.5/49.3/59.7 tok/s. No full-context inference claim.
- Local install under %LOCALAPPDATA%/Strata/engine-muse-tp2. SHA-256 verified. Restored automatic TP2 and chunk selection. An independently selected Engram Q8 mode lacked both adapter and table, so set off locally after backup in C:/Dev/load201/before-tp2.json. The distributed patch preserves explicit user settings. Installed runtime muse-check201 passed readiness and returned 42 for 13+29. Test server stopped. Desktop GUI not driven in this test.
- C:/Dev/load201/families.py compared --families with originals and exercised --family NAME --families for all 14 Flash and 15 Q4 selectors. All passed. Only Muse had weights registered. This is not end-to-end inference for other families.

## Upstream
git ls-remote upstream HEAD and releases/latest both resolve to v0.2.47 03bfd7fa6b43cb5cde8f060b01ffb526eda0d7b3, second parent of 26356f791. No new upstream paths in intake.py. No public advisories returned by the GitHub repository endpoint. No duplicate merge.
check_merge_preservation.py --base 60ae5d102 --fork 3a8ade04b --upstream 03bfd7fa6 --target f6701f2fec72dcf7a70b4b1f580711474f11fd08 --strict returned 1 for three review candidates. All 816 tracked fork changes present across 59 selected files. Reviewed both updated harness shell tests (node --test, 6/6) and the already-explicit HIP router arguments. No claim of exhaustive runtime equivalence. Reports in C:/Dev/load201/intake.txt and preservation.json.

## Risks and recovery
No Windows graph performance parity guarantee. Verify long context, vision, full model matrix and non-Windows engines separately. The original component remains unchanged. After stopping the app, restore local settings from the backup if still applicable. For distributed installs use Restore in Strata-TP2.cmd.
