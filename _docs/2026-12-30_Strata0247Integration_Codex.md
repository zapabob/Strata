# Strata 0.2.47 source integration

## Scope

Keep the published 0.20.0 release and catalogue patch unchanged. Integrate Niko1221/Strata v0.2.47 (03bfd7fa6, annotated tag peeled) into the Hakua source at 3a8ade04b. No product build, model inference, installation or release. Canonical pre-implementation prompt and automated review skill unavailable as previously recorded. Continued under the stricter implementation gate with manual review.

## Merge

Created C:/Dev/g247 with git worktree add -b integration/official-0247 from 3a8ade04b. Ran git -c merge.conflictStyle=diff3 -c rerere.enabled=false merge --no-ff --no-commit 03bfd7fa6. Common ancestor 60ae5d102. Resolved 57 paths. Use git diff --name-status HEAD^1 HEAD on the merge for the complete change list.

- Kept Hakua product versions, Windows manual update policy and strict bridge authentication. Read request bodies for the official Win32 bridge. Combine one Windows hardware snapshot with the existing topology checks, cache and protection against late results. Kept redirected Documents support and custom search provider. Merged translations by key.
- Retained the Q4 cache ownership checks before new arena operations, direct split tensor handling, context window guards and Glimmer telemetry for Engram, QSA and SSD. HIP router arguments were already explicit. Preserve the exact MSVC wide-object alias alongside upstream translation-unit matching.
- Combine launch plan caching with custom families, dense trial, DeepSeek placement and engine entries. Preserve private memory and Photon request handling. Retain DeepSeek's separate vision tower and exercise two CUDA cards in the policy test.
- The static review flags two shell tests replaced by upstream's tests for the changed transport. The old judge remains unreferenced. Obsolete upstream Windows polling and encoding utilities are removed. The other two flags are the fork version in CMake and the equivalent explicit HIP router arguments.

## Checks

- npm ci --offline --ignore-scripts --no-audit --no-fund in the new host checkout. npm run typecheck passed. node --test on v0247-app-fixes, cpu-profile-readiness, sandbox-layout, custom-models, guided-setup-empty-catalog, hardware-slow-probe, agent-tools-settings and windows-gpu passed 100, skipped 3. The slow probe fixture now supplies the 16 logical processors of its simulated CPU instead of mixing it with the 12-thread test host. glimmer-catalog, monitor-gpu-load-hint, native-hakua-chat, native-models-context and native-settings passed 22.
- Playwright catalog-recovery.mjs and model-picker-both-sources.mjs passed, including all eight picker checks.
- uv run --no-build --no-project --python 3.12 with pytest 9.1.1, textual 8.2.8, Jinja2 and PYTHONPATH covering terminal/tools, terminal and terminal/serve. Textual was missing offline. The first collected run of v0247_l3_qwen4_control, launch_advanced_latency, nemochonk_launch_plan, vision_elastic, caller and check_isa_guard passed 121 with 2 failures. Fixed DeepSeek exclusion and added runtime dependency psutil 7.2.2 to the isolated test environment for opt-in caller metadata. Rechecked both affected suites together with Glimmer drafting, launch choices, family and reader relocation. 83 passed and 9 subtests passed. Separate engine_library, engine_library_shapes, model_folder_case and five test_muse modules passed 78.
- cargo metadata --offline --locked --no-deps passed. rustfmt unavailable. Python AST check on staged Python changes, release_manifest.py --check and git -c core.whitespace=cr-at-eol diff --cached --check passed. Plain Git whitespace check flags upstream CRLF lines.
- python -B tools/hakua/check_merge_preservation.py --base 60ae5d102 --fork 3a8ade04b --upstream 03bfd7fa6 --target cd0a787407d89d661f205bb4a647ac1584b4ce44 --output ../final-audit247.json used the tree before this log. 59 files, 816/816 selected fork edits, 2/2 upstream edits in those inventories, four review paths noted above. These counts do not cover every runtime path.

## Open validation

The product binaries remain 0.20.0 plus the local catalogue overlay. Native Rust, C++, CUDA, SYCL and HIP changes have not been compiled or verified on devices. The full host and terminal suites, shell transport, installed upgrade and all-model parity remain unqualified for this integration. Validate those before using the source as a release candidate.
