# Strata 0.20.0 catalogue patch 1

The user requested patch distribution without a full build. The original GitHub release is immutable. Its tag, install packages and checksum set remain unchanged. The ordinary product release workflow matches tags against the full app manifest. Use the separate catalog-patch-1-0.20.0 Git tag and a direct ZIP link in README.md and README.ja.md for this unsigned overlay.

The canonical prompt was still unavailable. Applied the stricter existing implementation gate and manual review. The scripts and bilingual instructions in tools/release/catalog-patch are also packaged in the adjacent ZIP as UTF-8 with CRLF via Python zipfile. SHA-256 23fcd113c7ee26e9f55b91a1e189c128d1e6dc6c46bb8a4aae7bee6cf1b49c53.

The Node script performs the same optional access as 9754a08da on the exact v0.20.0 ModelRun asset. It requires the original build record and one of two known hashes. It stages and validates the replacement before renaming it. Restore reconstructs the exact original bytes. Original build metadata intentionally describes the unpatched file. Restore before comparing the tree to the original manifest.

Verified the original portable archive against SHA256SUMS. Extracted its dist, Node executable and desktop executable in a separate directory with spaces. Ran cmd.exe /d /c Strata-Catalog.cmd with C, A, A, R, C, A. Verified exact byte equality after restoration and refusal of a one-byte modification. A first tamper test used a relative executable path that Python could not locate. The absolute path run confirmed rejection and unchanged bytes.

The first preview lacked a host. Repeated against the isolated Host with the production Playwright preview and routed the exact patched ModelRun JavaScript from the test directory. The models screen showed Expert settings with families missing and null, one patched module request per page and no page errors. No CUDA build or changes to installed files. Remaining risk includes stale browser caches and applications left running during replacement. Check the public download hash after publishing.
