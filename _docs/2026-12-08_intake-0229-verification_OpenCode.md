# 2026-12-08 intake-0229 verification (fork feature survival + tests) — OpenCode

## Overview
Verified the 0.2.29 intake merge in `H:\Strata\worktrees\intake-0229` (fork main `2ed0affd9` committed;
6,823 uncommitted intake changes on top). All 7 listed fork features survive; the port_checklist
(6 engine-side Q38 items) is satisfied after restoring 3 lost blocks in `engine/CMakeLists.txt`
and 1 lost stub branch in `engine/cmake/strata_gpu_engine.cmake`. Target suites green (27 passed),
ruff green, `bump_hakua_product_version --check` green; `release_manifest --check` has 1 remaining
failure that pre-exists on fork main (not an intake regression).

## Background / requirements
- Subagent verification task: confirm 7 fork features + 3 test suites + 2 tool checks + node --check,
  review the intake-evidence port_checklist, minimal fixes only.

## Assumptions / decisions
- Restoration source = fork main HEAD `2ed0affd9` (the task's reference commit), blocks restored
  verbatim into the intake's restructured files.
- The loop-adapter stub else-branch was restored because the 0.2.29 intake tree still calls
  `loop_adapter()`/`build_loop_schedule` **unconditionally** in `prefill.cpp` (9 calls) and
  `generate.cpp` (5 calls); only `verify.cpp`/`session.cpp`/`conversation_state.cpp` gained
  `#ifdef STRATA_WITH_LOOP` guards. Without the stub, a CUDA/HIP build of any non-q4_lite
  geometry still links unresolved loop_* symbols.
- `docs/data/release.json` `engine_source_version` 0.1.75 → 0.1.77: the intake bumped the engine
  CMake project version to 0.1.77 and `bump_hakua_product_version --check` already expects it.
- The pre-existing `tools/packaging/README.md` LINES-rule failure was NOT fixed: the fork rewrote
  that page as the Hakua third-party notices (commit `bf38a3c18`), so the rule matches nothing on
  fork main too (`release_manifest.py` is byte-identical to HEAD). Fixing it is a fork-main policy
  change (drop/re-target the LINES entry), left to the caller.
- q38 subtree (`engine/q38`, 140 tracked files) and the evolution sidecar tools are byte-identical
  to fork HEAD (EOL-only differences elsewhere in tools/evolution).

## Changed files
- `engine/CMakeLists.txt` — restored 3 fork blocks lost by the intake rewrite: (1) fork tests block
  (ink_stage_policy_test, ink_loop_entropy_guard_test, q4_lite_gguf_test) after gguf_geometry_test;
  (2) `STRATA_ENABLE_Q38` option + `add_subdirectory(q38)` after the inkling2 block; (3)
  `STRATA_BUILD_ERGO` option + `add_subdirectory(src/ergo)` after q38 (HEAD placement).
- `engine/cmake/strata_gpu_engine.cmake` — restored the `else()` branch compiling
  `src/kernels/loop_adapter_stub.cpp` when `STRATA_WITH_LOOP_BUILD` is off.
- `docs/data/release.json` — `engine_source_version` "0.1.75" → "0.1.77".

## Commands run
- `ruff check terminal tools tests` → All checks passed (exit 0), re-run after edits, still green.
- `py -3 -m pytest terminal/serve/test_loop_controls.py terminal/tests/snapshot/test_drafting_word_restart.py terminal/tools/test_qwen4_engine_gate.py -q` → **27 passed** in 248.85s (9+5+13, matches the 2026-12-08 symbol-restore record). Run before the CMake/JSON edits; no Python file was changed afterwards, so no re-run needed.
- `py -3 tools/release_manifest.py --check` → before: 2 problems (CMake 0.1.77 vs engine_source_version 0.1.75; packaging README rule). After the release.json fix: 1 problem (pre-existing packaging README rule).
- `py -3 tools/bump_hakua_product_version.py --check` → OK, product 0.11.10, engine (separate) 0.1.77 0.9.0-metal (exit 0).
- `node --check app/host/server/native-control.mjs` → exit 0.
- CMake if/endif + foreach/endforeach balance check on both edited CMake files → balanced.

## Feature survival (verification 1)
1. `terminal/strata_cli/launch/settings.py` `check_qwen4` + `effort`/`loop`/`ple` LaunchSettings fields — YES.
2. `terminal/serve/server.py` `loop_think_id_args` + per-request Loop controls (3 call sites) — YES.
3. `terminal/strata_control/qwen4_family.py` `ENGINE_FEATURE_MIN` + `engine_has` gate — YES.
4. `app/host/server/native-control.mjs` `startGuard` + `providerMetrics` + `providersFile`; `index.mjs` passes `providersFile:join(store.DATA_DIR,'model-providers.json')` — YES.
5. `terminal/serve/server_parts/photon.py` (hash-identical to fork main) + `tools/evolution/` (20 files; sidecar pack/distill/mqi identical; 17 others EOL-only) — YES.
6. `terminal/tools/qwen4_split_gguf.py` streaming default + `--mmap` (hash-identical to fork main) — YES.
7. `ruff.toml` — YES.
None of the 7 needed restoration; the losses found were the engine CMake blocks above.

## port_checklist (verification 3, from H:\Strata\intake-0229-evidence\manifest.json)
1. model_family.hpp Qwen38 family/from_arch/runs — present (Qwen38Dense, arch "qwen35" mapping).
2. family_layout.hpp qwen38 geometry/layout — satisfied by the qwen35-arch geometry path + the
   self-contained q38 subtree (its own quant_tensor/universal_layer geometry); no "qwen38" key
   exists in family_layout.hpp at fork HEAD either (not an intake loss).
3. engine/CMakeLists.txt add_subdirectory(q38) — was LOST, restored (+ `STRATA_ENABLE_Q38` gate).
4. engine/q38 --serve stdin/stdout protocol with prompt progress — present (protocol_output.hpp
   `q38_format_done`, protocol.hpp, input_reader.hpp).
5. engine-component.json schema 2 + BUILD.json — present at `engine/q38/engine-component.json`
   (`"schema_version": 2`) and `engine/q38/BUILD.json`.
6. engine_component.py qwen38 backend/platform — present (`strata-q38.exe` naming, `qwen38_dense`
   runner; file content identical to fork HEAD).

## Test / verification results
- Target suites: 27 passed, 0 failed.
- ruff: green. bump check: green. node --check: green. release_manifest: 1 pre-existing problem.
- Known (from the symbol-restore record, out of this task's scope): `test_qwen4_parallel.py`
  still has 6 failures pending the third wiring ring (engine_args dispatch, strata_mcp rows,
  MockEngine parallel note).

## Residual risks
- The restored CMake blocks were not compiled (no CMake configure run; blocks are verbatim fork
  HEAD text and the referenced directories/tests all exist in the tree).
- `tools/packaging/README.md` LINES rule stays red until the fork-main fix (drop or re-target the
  entry in `tools/release_manifest.py` LINES).
- The intake's upstream reference in `docs/data/release.json` still says v0.2.26 while the intake
  is 0.2.29 — the caller's release/bump step owns that refresh (`--write` after bumping).
- Pre-implementation canonical `C:\Users\downl\_docs\prompts\CLAUDE-FABLE-5.md` was MISSING
  (PC baseline blocker recorded; continued under the stricter applicable AGENTS/SOP rules).
- Not run: full `python tools/check`, real CMake configure, real-model starts.

## Next actions
- Caller: review + commit the restored engine CMake blocks and the release.json engine_source_version.
- Fix the stale packaging/README.md LINES entry on fork main (separate fork commit).
- Optionally finish the test_qwen4_parallel.py third wiring ring (per 2026-12-08 record).
