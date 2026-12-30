# Local v0.20.0 catalogue patch installation

## Request and boundaries

Bring the registered Windows desktop up to the published catalogue fix without a rebuild. The canonical pre-implementation prompt remained absent. Used the stricter existing MILSPEC and implementation gate checks. No engine, CLI, model, profile or release asset was replaced.

## Verification and action

The public ZIP returned HTTP 200 and matched the published SHA-256 23fcd113c7ee26e9f55b91a1e189c128d1e6dc6c46bb8a4aae7bee6cf1b49c53. All three ZIP entries passed CRC validation. The uninstall registry identified Strata 0.20.0 in C:/Dev/installed-0.17.0/Strata. Get-CimInstance Win32_Process showed no running Strata process or executable under that folder before application. Verified the bundled node.exe digest and that the ZIP script matched the reviewed source after CRLF normalisation.

Ran the archive script on stdin via node/node.exe - check, then apply, then check in that folder with NODE_OPTIONS and NODE_PATH excluded. host/dist/assets/ModelRun-QgPvEbdI.js moved from 5cc2eba7e6f5b12ba1c89c1e89463d0d8c4e498269beab45e232417437b8f9d0 to 59904ea6fc69b89f7a2391114995cfe8db4e3350a329db6998d9ded0381a89ad. No patch scripts were installed. For rollback use R in the distributed command file beside the desktop executable.

Used the isolated gui246.py test harness with the installed Host and bundled Node. Playwright loaded the model route in the production preview and fetched the changed module from that Host. Its HTTP body matched the patched digest. Both missing families and null families showed Expert settings without a page exception. Synthetic catalogue responses covered the two failure cases, not live GPU inference. The build record intentionally still describes the original release.

## Separate upstream review

git fetch --no-tags upstream main found v0.2.47 at 03bfd7fa6. git merge-tree --write-tree --name-only --no-messages HEAD upstream/main at 591484092 listed 57 conflicts. The new upstream revision is outside the v0.20.0 overlay. Keep integration and validation separate from the immutable product release.
