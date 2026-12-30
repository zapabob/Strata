# Windows upgrade preparation and immutable app checks

## Requirement and decision
Prepare a recoverable upgrade and preserve the unsigned candidate between qualification and packaging. Windows registration and the Start shortcut identify C:/Dev/installed-0.17.0/Strata as 0.16.0. A second local Programs installation was left alone. Copied the registered installation only into LOCALAPPDATA/StrataUpgradeBackups/0.16.0-before-0246/Strata.zip. Compared all 27,943 member hashes against originals and recorded verified.json. No installer or registry changes.

## Findings and changes
- Before launching, the fresh Tauri mapping matched all 27,717 entries returned by tools.release.manual_windows_gate.source_inventory, including the four .gitignore members. The first self-test passed 13 steps yet added 299 cache files. A successful start alone is insufficient for qualification.
- app/desktop/src-tauri/src/main.rs sets PYTHONDONTWRITEBYTECODE after the Host environment is sanitized, covering both a real launch and the self-test. Added environment checks to the existing Rust tests. app/desktop/scripts/host-qualification.mjs now checks for Python bytecode and empty cache directories after Host shutdown. Added both rejection cases in host-qualification.test.mjs. Rejected weakening the installer membership check. Left the old test binary and cache examples outside the test app.
- In C:/Dev/self246clean, used a fresh profile and replaced only the reviewed shell after removing the generated caches from the test tree. The runtime resource source and incremental Cargo output are distinct. The fresh mapping is used for comparison.

## Commands and verification
- python -B -m unittest discover -s tools/release -p test_manual_windows_gate.py ran 42 tests, 41 passed and one symlink test skipped for permissions. Node 24 --test for host-qualification, cards-integrity, native-only and windows-engine passed 9/9 (C:/Dev/winmanual246.log and winqual246.log).
- Public icons temporarily staged from the pinned receipt. cargo build --offline --locked --release --features native-only,tauri/custom-protocol --jobs 1 completed with two warnings (desktopclean246.log). Shell SHA-256 4806b6ea3a26767939452037b91a9e1d41613e82fcb136481fb5dd94869d638b.
- strata-desktop.exe --self-test=C:/Dev/self246clean/after.json passed 13 checks with no cache files. qualifyPackagedHost on the assembled layout passed on port 60997 (hostqual246clean.log). Python hashlib.file_digest over all 27,717 files matched after both launches, including the updated shell. See self246clean/all-hashes.json for the before state and after-hashes.json for verified state.
- This is a shell and resource check. The native build, actual NSIS installer, preservation test during upgrade, live model execution and release publication are separate tasks.

## Shell regression evidence
cargo test --release --locked --offline --features native-only,tauri/custom-protocol --jobs 1 -- --test-threads=1 passed 101 with one opt-in test excluded (C:/Dev/shelltests246.log). Executed the built test binary with --ignored --exact tests::host_profile_real_process --nocapture, STRATA_TEST_NODE pointing to the staged runtime and PYTHONDONTWRITEBYTECODE initially set to 0. Exit 0, 1 passed (C:/Dev/shellprofile246.log). Public icon files restored. No changes to native compilation inputs.
