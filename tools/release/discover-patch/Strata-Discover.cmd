@echo off
setlocal
cd /d "%~dp0" || exit /b 1
if not exist "node\node.exe" goto missing
if not exist "strata-desktop.exe" goto missing
if not exist "discover-patch.cjs" goto missing
set "NODE_OPTIONS="
set "NODE_PATH="
echo Close Strata before applying or restoring this patch.
%SystemRoot%\System32\choice.exe /C ARCX /M "Apply, Restore original, Check, eXit"
if errorlevel 4 exit /b 0
if errorlevel 3 (set "mode=check") else if errorlevel 2 (set "mode=restore") else if errorlevel 1 (set "mode=apply") else exit /b 1
"%~dp0node\node.exe" "%~dp0discover-patch.cjs" %mode%
set "status=%errorlevel%"
pause
exit /b %status%
:missing
echo Extract both patch files next to strata-desktop.exe in your Strata v0.20.1 folder.
pause
exit /b 1
