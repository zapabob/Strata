# Muse load recovery on Windows — 2026-12-31

## Scope and decision
Restore generation for the installed 0.20.1 Muse Glimmer CHiPS UD IQ4_XS on RTX 5060 Ti + 3080. Local workaround only. The canonical CLAUDE-FABLE-5.md and agent-self-review-evolution skill were absent. Applied the stricter AGENTS, MILSPEC and implementation gate requirements. No system restart, rebuild, release or model edits.

## Evidence and change
The desktop probe of 142 tokens stalled for over 250 seconds after READY with FFN TP2. A reversed-card standalone probe still logged mapped pseudo P2P with GLIMMER_PSEUDO_P2P=0 and timed out after 88 seconds. GlimmerSoloRoute::use_pseudo_p2p selects it whenever TP2 is active. This does not isolate the underlying GPU synchronisation defect. Layer splitting alone exhausted GPU 1 workspace at a 64 MiB allocation.
Backed up %LOCALAPPDATA%/Strata/install/strata-glimmer-chips-ud-iq4_xs.json to C:/Dev/load201/original.json before atomic replacement. Set only env GLIMMER_PSEUDO_SLI=0, GLIMMER_PSEUDO_P2P=0, GLIMMER_PREFILL_CHUNK=512. To roll back when stopped restore that backup if no later changes exist.

## Commands and verification
- nvidia-smi, runtime/app-1.server.log, install/strata-glimmer-chips-ud-iq4_xs.log and desktop logs.
- strata.py profile create muse-check201 --from-config <installed config>, runtime start --profile muse-check201 --wait 120. Ready, ctx=131072, draft=1, rank allocation 10.28/7.94 GiB. One-token readiness passed.
- POST /v1/chat/completions temperature 0, 13 + 29 returned 42, 72 generated tokens including thinking. See runtime/muse-check201.server.log. runtime stop --profile muse-check201 succeeded. Inactive test profile retained.
- Node checkAndParseRunConfig in installed host accepted all three overrides with zero issues. Python JSON comparison against backup verified all other fields unchanged.

## Review and residual risk
Kept generation probe intact. No assertion of TP2 repair, throughput parity, full-length generation or image QA. Desktop write request refused before dispatch by window authentication. Verify Load in active GUI. Recheck overrides after model reconfiguration. Investigate mapped transfer waits separately before restoring TP2.
