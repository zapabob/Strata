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
