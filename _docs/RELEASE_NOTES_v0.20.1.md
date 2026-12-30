# Hakua / Strata 0.20.1 for Windows x64

For a first installation, download **Strata-All-in-One-v0.20.1-windows-x64-cuda135.zip** and **SHA256SUMS**. Check the archive with PowerShell before extracting it.

~~~powershell
Get-FileHash .\Strata-All-in-One-v0.20.1-windows-x64-cuda135.zip -Algorithm SHA256
~~~

Compare the result with the matching line in SHA256SUMS. Close Strata, extract the whole ZIP to a short local path and run Start-Strata.cmd. The archive includes the desktop app, CLI, Flash and Q4 Lite engines. Both engine builds include Muse-Glimmer. The separate setup and portable ZIP contain the app and CLI only. Back up settings and chats before upgrading.

These are **unsigned manual downloads**. Supply your own model weights, any compatible drafter and NVIDIA driver. Remote Engram lookup can send queries off the machine when enabled. Review the [0.20.0 feature and privacy notes](https://github.com/zapabob/Strata/releases/tag/v0.20.0) if upgrading from an earlier series.

## Changes

- Merged [upstream 0.2.47](https://github.com/Niko1221/Strata/releases/tag/v0.2.47) with Hakua's model routing, GPU role selection and per-model context settings.
- The Models page handles an incomplete catalogue and can recover when data returns. The 0.20.0 catalogue patch is already included.
- Launch planning reuses catalogue lookups. Model management supports removing an orphaned registration when its drive is unavailable.
- The Windows packages retain the two CUDA geometries. Use the All-in-One download to update both engines.

## Verification and limits

Playwright covered catalogue recovery, the model picker and production GUI. The installed Windows app passed its 13-step self-test. The installed Flash and Q4 Lite builds each reproduced 28 reference rows of 202,048 Muse logits on an RTX 5060 Ti. This short comparison does not measure long-context speed. Dual-GPU operation and image inference were not verified for this release. The CUDA packages do not include a separate picture reader.
