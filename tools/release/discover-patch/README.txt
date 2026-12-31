Hakua / Strata 0.20.1 Windows x64 — Discover Patch 1 (unsigned)

「モデルを探す」で利用可能なバージョンがないときの表示エラーを修正します。
1. Strataを完全に終了します。
2. Strata-Discover.cmd と discover-patch.cjs を strata-desktop.exe と同じフォルダーに展開します。
   All-in-Oneの場合は初回起動後の %LOCALAPPDATA%\Strata\AIO\0.20.1-… フォルダーです。
3. Strata-Discover.cmd を開き、Aで適用、Cで確認、Rで元に戻します。
4. PATCHED と表示されたらStrataを起動します。すでにPATCHEDなら再適用は不要です。

Close Strata. Extract both scripts beside strata-desktop.exe. For All-in-One,
use the installed copy under %LOCALAPPDATA%\Strata\AIO after the first launch.
Run Strata-Discover.cmd. A applies, C checks and R restores the original files.
Launch Strata after PATCHED appears. If PARTIAL appears, apply or restore again.
Only index.html and the ModelDiscover JavaScript module change. The original
build receipt stays intact. Restore before checking against that receipt.
No model files, chats, settings, CLI or engines are modified.
