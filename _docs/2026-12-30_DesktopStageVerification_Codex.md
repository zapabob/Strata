# Isolated desktop verification

## Request and implementation
Verify the merged unsigned Windows candidate without changing the installed profile. Source bcf47328d41a68b294742d3a52662eb5e7026c8a was pushed to integration/official-0246. The merge inventory check on this commit retained 816 of 816 recorded edits and additions. See C:/Dev/finalaudit246.log. Static coverage cannot prove behavior.

## Commands, evidence and review
- From app/desktop/src-tauri, CARGO_TARGET_DIR=C:/Dev/d246, STRATA_NATIVE_ONLY=1 and STRATA_PUBLIC_PACKAGE=1, cargo build --offline --locked --release --features native-only,tauri/custom-protocol --jobs 1 finished with two warnings in 8m14s (C:/Dev/desktopfinal246.log).
- Review found stale assets in the incremental build directory. Kept that directory intact and built C:/Dev/self246final/app with the desktop binary and staged runtime resources, copying host/dist from the fresh web build. Compared all 155 UI files byte for byte against both the Cargo output and isolated copy. Rejected shipping the incremental directory.
- With STRATA_DESKTOP_DATA_DIR=C:/Dev/self246final/profile, strata-desktop.exe --self-test=C:/Dev/self246final/report.json returned 0 with 13 successful steps. This covers the shell without an engine. It does not exercise an installed upgrade or inference.
- The two native build commands in the previous log started with this exact commit. At the checkpoint Flash was at 53/389 and Q4 at 53/396, both still compiling. Review C:/Dev/r246f.log and r246q.log plus the respective hakua-compile logs before staging. Keep the native source commit fixed until component verification completes. Next verify both manifests, package contents, isolated upgrade and inference before manual unsigned publication.
