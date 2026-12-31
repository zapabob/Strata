# Hakua / Strata 0.20.2 for Windows x64

The Models page handles empty version lists. Muse TP2 now coordinates work across CUDA devices with events. The build retains the upstream 0.2.47 integration and the Hakua per-model settings. Two compatible GPUs are needed for TP2.

## Installation

Back up your profile and close Strata. If you applied TP2 Patch 2 on 0.20.1, use its restore option before upgrading. Neither old patch is needed on 0.20.2.

- For a complete installation with Flash and Q4 Lite, extract the All-in-One ZIP into a short local path and run `Start-Strata.cmd`.
- To update the desktop app and CLI in place, run the setup executable and select your existing folder. Standalone app packages require a matching engine installation.
- For a portable app, extract the entire portable ZIP to a new directory.

All three packages are unsigned. Compare the SHA-256 of your download with the same release's SHA256SUMS. Supply your own model weights and NVIDIA driver. The CUDA 13.5 builds target sm_86 and sm_120.
