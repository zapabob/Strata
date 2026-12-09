# The light-cone gate toggle: the GUI/CLI plan (the next session's scope)

Status: the CLI vertical is done and committed (cfbe0383b); the GUI toggle and the
Playwright E2E are scoped here for the next session.  Recorded 2026-12-09 evening.

## What exists

- **The engine gate**: `STRATA_HP_LIGHTCONE` read once per engine process
  (`hp_lightcone_gate()`, the function-local static) - the process-level toggle, the
  default OFF.
- **The CLI flag**: `strata launch --hp-lightcone on|off|auto` (auto = the environment
  rides as before).  The flag lands in the launch settings and the runner injects
  `STRATA_HP_LIGHTCONE=1/0` into the launch's `env` block, which the runtime host hands
  to the server and the server to the engine.

## The GUI toggle's plumbing (the investigated path)

1. **The Settings panel**: `app/host/src/screens/Settings.tsx` tabs into the panels
   (`SettingsEngine.tsx`, `SettingsModels.tsx`, `SettingsTools.tsx`, ...).  The
   light-cone toggle belongs in `SettingsEngine.tsx` (the engine's decode feature).
2. **The toggle row**: `SettingsTools.tsx`'s pattern ("Every row is a switch") - a
   labelled row with the switch, bound to the host's setting.
3. **The host's setting**: the toggle writes the host's setting (the app's settings
   store) - a new `hp_lightcone` key (`on` / `off` / `auto`), the same tri-state the CLI
   flag takes.
4. **The launch integration**: the host's model start
   (`native-control.mjs::startModelsFolder({folder, choice, stopRunning})`) carries the
   choices to the control; the control's run config gains the same `env` injection the
   CLI's runner does.  The env reaches the engine through the same chain the CLI uses
   (the runtime host's `os.environ.copy()` plus the config's `env` block).
5. **The relaunch semantics**: the gate is process-level, so flipping the toggle stops
   the running model and restarts it with the new value - the Settings row says so in
   its description.

## The Playwright E2E (the regression)

The host serves the UI on its loopback port (47831 in the current install); Playwright
drives it:

1. Open the Settings → Engine panel; find the light-cone row (the
   `data-testid="hp-lightcone-toggle"`).
2. Read the row's state; flip it; assert the host's setting changed (`GET /settings` or
   the store's endpoint).
3. Assert the relaunch notice appears (the row's description says the model restarts).
4. The chat still answers after the relaunch (a one-turn smoke through the chat UI).
5. Flip it back; assert the state returns.

The CI story: the E2E runs against the dev host (`npm run dev` in `app/host`), not the
packaged shell - the same harness the desktop UI tests already use.

## The follow-ups recorded

- The bias[b] alignment: `BIAS_ALIGNMENT_NEXT.md` (the L1 metadata's `max_bias[c]` plus
  the Tier-2 addition) - the scoring formula's alignment with `qsa_index_kernel`.
- The byte-identity criterion is void for this model (the control experiment's
  non-determinism record in the implementation log); the toggle's E2E asserts the
  setting's state and the chat's function, not the output bytes.
