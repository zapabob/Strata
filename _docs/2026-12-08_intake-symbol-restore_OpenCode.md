# 2026-12-08 intake symbol restore (loop / qwen4 engine gate / launch checks) — OpenCode

## Overview
The upstream 0.2.26 intake replaced fork-side source files with versions that lack the fork's Qwen4 / Loop
feature blocks, while the fork's tests and callers survived. Restored the lost fork-side blocks from the
fork's git history (lineage commits `ac82c2677`, `0703867d1`, `67e389fdf`, latest states `643dd5419`,
`193504188`, `72c536a94`) so the three target suites pass again. No commit made (review left to the caller).

Note: the intake had actually lost whole feature blocks, not just 3 symbols: the engine-gate / parallel /
RAM-reserve / Metal-quant block of `qwen4_family.py` (~370 lines), the per-request Loop controls of
`server.py`, the `user_args` loop-cd flags, the `LaunchSettings` `effort`/`loop`/`ple` fields, and the
`qwen4_kind` feature-probe + parallel wiring. Each restoration is a verbatim fork-history block, minimally
adapted to the current file structure.

## Background / requirements
- Subagent task: restore `check_qwen4` (ac82c2677), `loop_think_id_args` (0703867d1), `ENGINE_FEATURE_MIN`
  (67e389fdf); make the three target test suites pass; keep `ruff check terminal tools tests` green; no commit.

## Assumptions / decisions
- Restoration source per file = the newest commit in any ref that contains the needed symbol
  (pickaxe-verified): settings.py→ac82c2677, qwen4_family/qwen4_fit/qwen4_kind→643dd5419,
  server loop feature→193504188, user_args→72c536a94.
- The fork's own v0.11.10 (b51746811) had ALREADY lost the loop-per-request and check_qwen4 features in its
  lineage merge; the surviving tests (identical to 643dd5419's) are the spec, so the old-lineage behavior
  was restored, not the v0.11.10 state.
- Kept current-file lines that are newer lineage content and not test-pinned (LOOP_WORDS wording,
  `engine_args` vision line, `mtp_engine_args` without `mac_gguf`, `mtp_auto_*` signatures).
- Skipped (not needed by target tests, left as-is): `mtp_files_missing`, `effort_keys`/`THINKING_WRITTEN_KEY`,
  `strata_install_names`, `mtp_auto_off_build`, fork `extra_args`, `q4s_engine` attr on StrataEngine.

## Changed files
- `terminal/strata_cli/launch/settings.py` — `effort`/`loop`/`ple` LaunchSettings fields (fork ac82c2677);
  `check_qwen4` + `_check_qwen4_gguf` (ac82c2677 verbatim) between `check_ling32` and `check_context`.
- `terminal/serve/server.py` — `loop_think_id_args` (0703867d1 verbatim; think-token literals repaired via
  chr() writes) + start-engine wiring (`extra`/`extra2`/`extra_args`); Loop per-request controls (193504188):
  sampling_keys loop block + `split` kwarg, Service.`loop_direct_t1` + `validate_loop_request`, `_run`
  routing, 3 HTTP call sites, `--loop-direct-t1` flag, main wiring (incl. `qwen4_kind` import);
  `check_request_sampling`/`sampling_defaults_from_config` loop validation (mirrors server_parts/http_api.py).
- `terminal/serve/qwen4_kind.py` — `parse_features`/`features`/`engine_reads_pictures`/`NO_IMAGES_REPLY`/
  `MISSING_REQUIRED_NOTE`/`draft_layer_off`; `strata_engine_args` head/tail (fork form), `_with_parallel`,
  `_requested_parallel`, `_with_vision_reserve`.
- `terminal/strata_control/qwen4_family.py` — PACKAGE_PROGRAMS..`default_build_for`; PARALLEL_* +
  `ENGINE_FEATURE_MIN` + `installed_engine_version`/`engine_has`/`strata_parallel_ready`/`strata_vision_ready`
  + parallel_* helpers + `card_vram_gib`/`card_is_unified`; LOOP_ONE_REQUEST_NOTE; STRATA_* flag tables fork
  form; `vision_ready` fork form; Q5/Q6/Q8 GGUF rows + `GGUF_PLE_SHARDS`/`gguf_ple_kind`; `gguf_files`/
  `gguf_remote` shard2; WDDM `vram_reserve_args`; `required_files_missing`; RAM-reserve block.
- `terminal/strata_control/qwen4_fit.py` — `GGUF_QUANT_NAMES` 6 quants, `GGUF_PLE_BYTES_BY_KIND`,
  `_strata_contexts` (context_1m gating), `gguf_ple_bytes`, `VISION_RESERVE_ZERO_BUILDS`+`vision_reserve_zero_why`,
  parallel fit block (`parallel_slot_gib`/`parallel_fits`/`max_parallel`/`PARALLEL_SLOT_GDN_BYTES`).
- `terminal/strata_control/user_args.py` — `--loop-coda`, `--loop-cd-thinking`, `--loop-cd-think-ids` in
  USER_KEPT_FLAGS; `MULTI_VALUE_FLAGS["--loop-cd-think-ids"] = 2`.

## Commands run
- `py -3 -m py_compile` on all six files → exit 0 (re-run after every batch).
- `py -3 -m pytest terminal/tests/snapshot/test_drafting_word_restart.py -q` → before 4 failed/1 passed → after 5 passed.
- `py -3 -m pytest terminal/serve/test_loop_controls.py -q` → before 1 collection ImportError → after 9 passed.
- `py -3 -m pytest terminal/tools/test_qwen4_engine_gate.py -q` → before 1 collection AttributeError → after 13 passed.
- `ruff check terminal tools tests` → All checks passed (exit 0).
- Bonus: `test_q4_ram_reserve.py` 6 passed; `test_qwen4_parallel.py` 12 passed / 6 failed (see risks).

## Test / verification results
All three target suites green; ruff green; py_compile green. EOLs normalized back to CRLF after a Python
rewrite of server.py.

## Residual risks
- `test_qwen4_parallel.py` 6 failures need a third wiring ring not restored here (out of the 3-symbol scope):
  `server.engine_args` qwen4 dispatch to `qwen4_kind` (Serve ×4), `tools/strata_mcp.py` row fields
  `parallel_ready/choices/max` (CatalogRow ×1), MockEngine `batch_slots` note (MockEngine ×1).
- `strata_engine_args` WDDM/vision-reserve behavior is restored verbatim; on real Windows+NVIDIA hosts argv
  now includes `--vram-reserve 1536` again (fork-intended; unverified on real starts here).
- `q4s_engine` attr not restored: the `_run` q4s loop-key strip is a no-op until it returns.
- Pre-implementation canonical `C:\Users\downl\_docs\prompts\CLAUDE-FABLE-5.md` was MISSING (PC baseline
  blocker recorded; continued under the stricter applicable AGENTS/SOP rules).
- Not run: full `python tools/check`, host tests, real-model starts.

## Next actions
- Review and commit (caller). If desired, restore the third ring (engine_args dispatch, strata_mcp rows,
  MockEngine parallel) from 193504188/643dd5419 to green `test_qwen4_parallel.py` fully.
