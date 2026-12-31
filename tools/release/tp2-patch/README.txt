Strata v0.20.1 TP2 Patch 2 / Windows x64 CUDA 13 / unsigned
Close Strata. Extract these files beside strata-desktop.exe and run Strata-TP2.cmd.
C verifies the delta against the standard v0.20.1 installation. A applies. R restores the original engine selection.
Requires the original v0.20.1 Flash engine and the saved glimmer-chips-ud-iq4_xs profile.
Optional Q4 Lite v0.20.1 is checked and given a separate patched CLI as well.
Allow 4 GB free disk space. No admin rights or reboot required.
The desktop profile selects %LOCALAPPDATA%\Strata\engine-muse-tp2\strata.exe.
Q4 CLI users can explicitly run %LOCALAPPDATA%\Strata\engine-muse-tp2-q4\strata.exe.
Existing components, model weights, other profiles and explicit opt-outs are unchanged.
Restore preserves later settings and leaves inactive sidecar binaries in place.
Do not use on another version. Retain the .pre-tp2-patch2 settings backup locally.
If Engram Q8 is selected, configure its adapter and table or turn it off in settings.
The change is specific to Windows Glimmer FFN TP2. It does not add TP2 to other families.
