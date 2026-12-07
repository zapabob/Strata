# Hakua nav regression test (2026-12-07, OpenCode)

## Overview

Added `app/host/tests/browser/hakua-nav-regression.mjs`, an isolated E2E regression test for
the Sidebar Hakua memory button. It guards the fix that made `capabilities.hakuaChatbot`
reach the Sidebar (marker file `hakua-chatbot.enabled` / `STRATA_HAKUA_CHATBOT`,
`app/host/server/native-control.mjs`): without that capability the button used to
disappear from the navigation.

No commit was made; the file is left untracked for review.

## Background / requirements

- Parent session fixed `capabilities.hakuaChatbot` being undefined, so the `nav-hakua`
  button never rendered.
- A ground-truth probe (`app/host/tests/browser/probe-nav-hakua.mjs`, GET-only, real app at
  127.0.0.1:47831) confirmed the button renders on the installed app; the probe stays
  untouched as a diagnostic.
- Requested coverage: (a) button renders with `capabilities.hakuaChatbot: true`,
  (b) button does not render without the capability, (c) clicking it starts the Hakua
  dialog/chat path against a mocked `/api/hakua/access`.
- A GET-only cross-check against the real app (127.0.0.1:47831) added a fourth case:
  the first probe run of the day recorded `navHakua: false` while
  `capabilities.hakuaChatbot` was already `true` and the default instance was in
  `status: "error"`; a later probe run on the same bundle (`/assets/index-DT2TiQK4.js`,
  title `Strata v0.8.0 · Engine 0.11.1`) recorded `navHakua: true` with no instance
  ("no model loaded", Control reconnecting). The installed bundle's gating code is
  identical to the current source (`zn?.capabilities?.hakuaChatbot ? <button
  .nav-hakua>` with the same chip-key fallback), so the false reading was a transient
  moment on the busy/restarting app, not a different gate — unconfirmed, the probe does
  not record page errors or nav presence. The synthetic test now pins the errored-instance
  render so a real gating regression cannot pass silently.

## Assumptions / decisions

- Follows the existing pattern of `app/host/tests/browser/hakua-agent-memory.mjs`:
  esbuild fixture rendering only `<Sidebar/>`, mock host on a random 127.0.0.1 port,
  playwright-core with Edge (`STRATA_BROWSER_EXECUTABLE` overridable). No user profile,
  DB, model, GPU or engine.
- One fixture build reads `window.__HAKUA_CAPS__`, injected by an inline script the mock
  host serves; the mock's `/api/native` answers with the same capability state. This lets
  both the seeded state and the polled state agree per page, so one build covers both
  cases.
- The mock `/api/hakua/access` answers 404 `Hakua memory chat is off.` when the
  capability is off, mirroring the real gate in `server/index.mjs`.
- The click path under test is the managed local branch: no ready native instance, so the
  button posts to `/api/hakua/access` and the returned key/runtime/session feed
  `HakuaLlamaChat`. The native-transport branch (`/api/native/hakua-chat`) is already
  covered by `hakua-agent-memory.mjs`.
- `nativeSettled()` (exposed by the fixture) is used as the sync point before the negative
  assertion, instead of a fixed sleep.

## Changed files

- `app/host/tests/browser/hakua-nav-regression.mjs` (new)

## Implementation details

Case A (capability on, fresh page):

1. `/api/native` response asserts `capabilities.hakuaChatbot === true`.
2. The button (`aria-label` "Hakua memory chat", `.nav-hakua`) renders and is enabled
   (synthetic model loaded), and no dialog exists before the click.
3. Click records exactly one POST to `/api/hakua/access` with an empty JSON body (no ready
   native instance), and the "Hakua memory chat" dialog opens, receiving the access
   payload (Agent-memory fieldset present via `memorySessionId`).
4. Sending "Regression question" POSTs `/api/hakua/chat` with
   `authorization: Bearer synthetic-profile-key`, `runtimeId: '12345'`, the user message,
   per-turn `strata_memory` consent (`read:false`, `store_summary:false`, `turn_id`
   string), no `agent_memory`. The mocked NDJSON answer "Synthetic answer" renders.
5. Close removes the dialog; the nav button remains.

Case C (capability on, default instance `status: "error"`, nothing loaded — the exact
real-app state from the first probe run):

1. `/api/native` asserts the capability is on and the instance is errored.
2. The button still renders (disabled — nothing loaded, instance not ready), and no
   dialog opens by itself.

Case B (capability off, second fresh page):

1. `/api/native` response asserts `capabilities.hakuaChatbot` is absent.
2. After the native read settles, no `.nav-hakua` element and no "Hakua memory chat"
   button exist while the Sidebar itself renders ("New chat" present).
3. No additional `/api/hakua/access` call happened.

Both pages share one `pageerror` collector, asserted empty.

## Commands run

- `node app/host/tests/browser/hakua-nav-regression.mjs` (worktree root)

## Test / verification results

- Final version (cases A + C + B): PASS on 2 consecutive runs:
  `PASS nav-hakua renders with capabilities.hakuaChatbot (also while the default instance
  is errored), is absent without it, and clicking it opens the Hakua memory dialog and
  streams a chat turn over /api/hakua/access; no page errors.`
- First version (cases A + B): PASS on 4 of 5 runs. Run 1 failed before any assertion:
  Edge headless reported "Target page, context or browser has been closed" at the second
  `newPage()`, after case A had fully passed. A two-page control script passed, and the
  failure never reproduced (3 consecutive re-runs plus the final clean run all pass), so
  it is recorded as an environmental browser-process flake, not a test-logic defect.
- Baseline: `node app/host/tests/browser/hakua-agent-memory.mjs` still passes in this
  environment.
- Read-only cross-check with the real app (`probe-nav-hakua.mjs` and two throwaway
  GET-only diagnostics, all deleted afterwards): run 1 `navHakua:false` with
  `caps.hakuaChatbot:true` and an errored default instance; later run `navHakua:true`
  ("no model loaded", Control reconnecting); bundle gating identical to source. No state
  was changed on 47831, no POST/delete, no engine start, probe untouched.
- Git: only the new test file and this log are added by this work; no commit.

## Residual risks

- The Edge headless process can occasionally die mid-run on this PC (one observed case).
  A future runner could add a single launch retry if it recurs.
- The test exercises the managed/local access branch and the `/api/hakua/chat` stream;
  the native-transport branch and Agent-memory consent flows remain covered by
  `hakua-agent-memory.mjs` only.
- The mock's `/api/native` payload is a minimal valid subset of the real state; a richer
  real shape is not asserted here.

## Recommended next actions

- If a browser-test runner batch is introduced (see `_docs/2026-12-05_e2e-test-runner-selection_OpenCode.md`),
  register this file alongside `hakua-agent-memory.mjs`.
- Optional: extend the mock with a ready native instance to also assert the
  `/api/native/hakua-chat` branch triggered from the same button.
