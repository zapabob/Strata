# Strata 0.21.0 for Windows x64

This Hakua release merges upstream 0.2.48 with the Windows fork. It keeps Muse TP2, geometry-specific model loading and the local memory controls. The new harness reads SOUL.md and MEMORY.md. Settings > Chat > Chat context controls automatic summarisation.

## Which file to download

Both engines in the All-in-One include strata-vision.exe for compatible Qwen projectors on SM 86 and SM 120. Supply the matching mmproj separately. Muse uses Glimmer's built-in image support. The standalone desktop installer and portable app require a separate engine.

- Choose **Strata-All-in-One-v0.21.0-windows-x64-cuda135.zip** for local CUDA inference with both Flash and Q4 Lite. Extract the whole archive and follow the included instructions. Model weights are separate.
- Choose the setup EXE to update Desktop and the CLI in place. The portable ZIP contains the application for a separate directory. The standalone application downloads do not include both engines.
- These files are unsigned. Compare the SHA-256 of the chosen download with the matching line in SHA256SUMS before running it.

## Before upgrading

Glimmer and NCX now use distinct quantisation symbols. This fixes an SM 86 prefill failure when a mixed GGUF contains IQ3_S tensors (type 21).

Both Muse-Glimmer 1.5 30B models completed one upstream community benchmark run each with no failed or skipped requests. With TP2 on an RTX 5060 Ti and RTX 3080, a Q4_K DFlash draft and a 32K context, CHiPS UD-IQ4_XS reached a median 35.9 tokens/s across three short chats and 399.9 tokens/s on a 16,212-token prompt. Cyber Q4_K_M reached 36.2 and 400.7 tokens/s respectively. These tests measure speed only.

Stop inference and close Strata. If the old TP2 patch is active, restore normal routing with R in Strata-TP2.cmd. Keep the previous installation and a private backup of your profile. For rollback, close Strata and restore the previous version and matching profile together.

Windows cloud provider keys move to per-user environment variables. The connection file keeps references after successful migration. Environment variables are unencrypted. Re-enter credentials if you move the data directory. Earlier profile backups can still contain keys.

The two engine builds target different model geometries. Select Q4 Lite for a compatible model. The Q4 label in a quantised filename alone does not determine geometry. Build and routing tests do not establish inference speed or accuracy for every model or GPU pair.
