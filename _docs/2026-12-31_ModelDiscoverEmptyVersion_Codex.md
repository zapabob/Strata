# Strata 0.20.1 model discovery recovery

## Request and scope
Diagnose the desktop recovery screen and fix the installed application without rebuilding native engines or modifying chats or settings. The required CLAUDE-FABLE-5.md was absent. Applied the PC implementation gate, security, frontend and TypeScript checks. No release or driver changes.

## Diagnosis
The desktop Host completed engine detection in 9.2 seconds and the failure still occurred. A temporary loopback-only diagnostic captured only event categories and JS asset locations. Repeated TypeError at ModelDiscover-B2xzLQ23.js line 1 column 8602. Playwright against the same Host at /#/models?view=discover reproduced an undefined id read. The real catalogue included unavailable muse-glimmer with zero versions. The row was correctly retained, but its saved-engine lookup assumed a selected version. Earlier tab smoke checks did not wait for the lazy row to render.

## Change
Guard the readiness lookup in app/host/src/components/ModelDiscover.tsx when there is no current version. Keep the existing engine action for actual installed versions. Added an empty unavailable family to app/host/tests/browser/catalog-recovery.mjs. On the installed copy only, applied the equivalent expression to host/dist/assets/ModelDiscover-B2xzLQ23.js and mapped the URL in host/dist/index.html to a fresh query key. Originals verified against the portable ZIP and saved in C:/Dev/diag201. Diagnostic listener stopped and script removed. Installed HTML and JS now differ from the published archive. Rollback uses the two originals while Strata is closed.

## Evidence and limits
From app/host, node tests/browser/catalog-recovery.mjs failed before the fix and passed afterwards. node --test tests/discover-actions.test.mjs passed 13/13. node tests/browser/model-picker-both-sources.mjs passed 8/8. npm run typecheck and git diff --check passed. Japanese Playwright desktop Host test saw 11 rendered rows, one unavailable entry and no recovery screen. Repeated with the old module served at its original URL and after switching back from My Models. Native window automation was unavailable, so final WebView verification needs an app reload. A future package must include the source change. No change to the signed or unsigned release assets.

## Patch distribution
The original immutable release remains unchanged. The separate discover-patch-1-0.20.1 tag supplies tools/release/discover-patch/Strata-v0.20.1-Discover-Patch-1-windows-x64.zip. SHA-256 04aaf6a21c4077cb23f48ac69c56c19622cdf5997563e170fcc8f80b11430d7f. The English and Japanese README links target this archive.

Extracted the ZIP in C:/Dev/diag201/patch-test alongside the original portable build assets, receipt and bundled Node. Ran node/node.exe discover-patch.cjs in check, apply and restore modes. Both repeated operations were idempotent. Restored bytes matched the release. An unknown HTML file prevented any module change. Mixed known files were reported as PARTIAL and repaired. Both patched files matched the tested installation byte for byte. The interactive menu itself was reviewed only.
