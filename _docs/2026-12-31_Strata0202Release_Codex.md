# Strata 0.20.2 Windows release work

## Scope and inputs

Produce an unsigned Windows x64 desktop and CLI upgrade, portable app and complete Flash / Q4 Lite package from ab762e9d5, preserving settings and installed weights. Keep the v0.20.1 rollback and verify the installation before publishing. This release uses the existing 0.2.47 integration, Discover recovery and Muse TP2 scheduling changes. See the TP2 Patch 2 log for source regression tests.

## Execution and risks

The canonical CLAUDE-FABLE-5.md and agent-self-review-evolution skill were unavailable. Applied AGENTS, MILSPEC and Implementation Start Gate. No firmware, driver or reboot operation. The OS boot time changed to 19:56:23 during the interruption. Only the RTX 5060 Ti was enumerated afterwards. No new dual-GPU inference claim.

Rebuilt the public host bundle with the pinned Node and assets and staged Control with the version check. Commands and intermediate evidence are under C:/Dev/rel202. Ran build.cmd for the version-sensitive native objects using the original GPUCC entry points and CUDA 13.5 options. NVCC, MSVC and Rust had access violations before the interruption. Reused Q4 NCX only after the two preprocessor comparisons matched. Hy4 differed and was built separately. Recovered 20 object receipts, preserved three zero-length objects under .preboot and resumed missing jobs. The resumed command replaced build.log. Per-object logs remain. Retried cargo build --locked --offline --release --features native-only,tauri/custom-protocol --jobs 1. Prior cached reads disagreed with disk hashes. Used robocopy /J and check_backup.py for uncached backup comparison. Hardware cause unconfirmed.

Updated README.md, README.ja.md and docs/HAKUA_RELEASE.md for package selection and the old TP2 route. Corrected PowerShell pipe encoding and read the Japanese text back as UTF-8. Release gates remain pending until recorded below.

## Recovery and checks

The first resumed build completed six jobs but rejected the Q4 NCX command identity. Two other preboot JSON receipts contained only zero bytes. Retained these objects and receipts under .invalidated and rebuilt NCX, Flash generate and Q4 muse_glimmer_main. All 26 records passed the final check. The link wrapper initially resolved its own name, so it now invokes link.exe explicitly. Both link runs verified 82 explicit inputs each. Seven implicit Windows libraries in each review also matched the previous pinned library set.

Cargo succeeded with two warnings. The 0.20.2 desktop SHA-256 before bundling was dda80a246092346e584bd5c31e2e220c2d2f26f1035d99be70421bd2ba874ed8. python -B gui246.py passed 2/2 Playwright production checks. check_backup.py verified all 28,137 files against the rollback location. The previous NSIS installer was moved to rel202/previous-setup.exe after matching its published hash. Staging these release instructions does not qualify the candidate.

## Packaging and installation

- rel202/component.py compared the embedded CUDA images with the previous pinned releases. Flash 166/166 and Q4 Lite 168/168 matched. All 14 Flash and 15 Q4 selectors resolved. This tests routing, not inference on every model. Added the seven reviewed implicit system inputs to each receipt and verified the 16-file components with package_engine.py --verify.
- Final component manifest SHA-256 values are b89db9b9dbb1b1035abd1675cea522bf3bd2ad114ea59ef6af7ed847304e0dfe and 8b82f804a9bb20c9ba1cdfe754e65400ef3401b22c6b701dec7b7c4c3f95862e. The component source commit precedes the documentation and qualification commits. No native code changed after the builds.
- npm.cmd run tauri -- bundle --bundles nsis checked 194 digests, resource mappings, Host health, lock, version and shutdown. Setup /S in C:/Dev/test202/Strata and then C:/Dev/installed-0.17.0/Strata succeeded. The per-user uninstall entry points to the original folder at 0.20.2. Verified the one NSIS bundle marker change. Both --self-test reports in C:/Dev/test202 passed 13/13 with private profiles and both bundled CLI version checks reported 0.20.2.
- manual_windows_gate.py --build-stage produced appstage202. The first --build-all-in-one attempt passed an unset digest argument and was rejected before writing the stage. Rechecked the application receipt with cached and uncached reads. Retried with 61b94041c7d26313da1d983b7e5bb8b52baa77f22014a89d49f85d33e945c161 and both component pins. aiostage202 and the three copied release202 payloads passed verification. The independent release202/SHA256SUMS digest is 6144d078c4ecabfde927b5f4a6e904c37f2b97dd17f8f63bc9907cb323419870.
- rel202/install.py verified both versioned component directories with ordinary and uncached reads. Bundled Control engine_component.expand resolved Muse and Q4 Lite to their new 0.20.2 executables and both reported the expected version. Backed up the old local Muse route outside Git and restored only exe, cwd and lib_dirs from the pre-patch record. Legacy root-level 0.19.0 engine files are preserved. Use the bundled Control CLI and versioned components.
- The release manifest check initially caught six translated READMEs with stale download tags. Corrected their Windows links and verified tools/release_manifest.py --check. Keep the backup until a normal user session is verified. These tests do not establish RAM stability or RTX 3080 availability.

## Final gates

inc247/scan.py completed full cuobjdump SASS inspection of both final executables with no MMQ matches. Flash 14,350 functions and Q4 Lite 14,919 functions. Compared both binary hashes with their native-build records. Refreshed the English and Japanese installation overview. Froze docs/data/hakua-v0.20.2.SHA256SUMS and set the two release.json qualification flags. manual_windows_gate.py C:/Dev/release202 --manifest docs/data/release.json --tag v0.20.2 --sums-sha256 with the independent digest above and release_manifest.py --check both passed. Verify GitHub draft digests and the published tag against this commit. Manual installation only, no signed updater.
