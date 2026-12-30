# Model catalogue recovery after 0.20.0

## Scope and evidence

The GUI preservation review found the same 13 failing test names in C:/Dev/base246.log and C:/Dev/custom246.log. A component render failed with an absent families field. The installed ModelRun-QgPvEbdI.js also contains the unsafe access. The user requested no rebuild. This follow-up leaves tag v0.20.0 (ebd099a65), its assets and the installation unchanged.

The canonical CLAUDE-FABLE-5.md and agent-self-review-evolution skill were unavailable. Applied the existing MILSPEC and implementation gate guidance with manual review of the failing assertions, production source and test fixtures.

## Changes under app/host

- src/components/NativeModels.tsx guards the Muse effect dependency when families is absent or null. The model list already falls back to an empty array.
- tests/guided-setup-empty-catalog.test.mjs adds null coverage for both components, selects English for English copy assertions, and gives Array.find a synchronous busy predicate matching native.ts. A Promise returned by the general stub treated failed jobs as active.
- tests/custom-models.test.mjs checks the current launch-only branch, external adapter guard, custom label precedence, badge and full native state passed to the catalogue. Existing behavioural checks cover installed custom rows.

## Verification

Before the production change, both missing and null families threw on length. The guard removed both exceptions. Three job assertions still failed until the synchronous test fixture was corrected. No assertions were skipped.

From app/host

- node --test --test-reporter=tap tests/guided-setup-empty-catalog.test.mjs tests/custom-models.test.mjs passed 44/44.
- node tests/browser/model-picker-both-sources.mjs passed 8/8 Playwright checks with simulated models.
- npm.cmd run typecheck and git diff --check passed.

## Remaining scope

Component rendering covers missing families. The picker exercise does not simulate an incomplete catalogue in the installed desktop. The source checks for custom models depend on implementation syntax. Run the desktop tests against the next packaged release before claiming an installed fix. The full host suite was not rerun.

## Browser follow-up

Added app/host/tests/browser/catalog-recovery.mjs. Run node tests/browser/catalog-recovery.mjs from app/host. Playwright intercepts all requests and mounts the real NativeModels component with a synthetic native state. The test exercises an omitted families key, null and a restored empty array in one session. It checks the empty state, the second Muse probe and the resulting button, and rejects browser exceptions.

Initial fixture review found that an unhandled /api/native refresh could overwrite the empty state with an error. Returning the same initial snapshot on refresh removed this race. Three consecutive runs passed. Substituting only the v0.20.0 NativeModels.tsx via an in-memory esbuild plugin reproduced the undefined length error before the first Muse probe. No packaged assets, GPU or user settings were involved.
