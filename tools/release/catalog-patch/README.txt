Strata v0.20.0 / Windows x64 / Catalog patch 1 (unsigned)

モデル一覧の families が未設定、または null のときに画面が開かない問題を修正します。
1. Strata を完全に終了してください。
2. ZIP を展開し、Strata-Catalog.cmd と catalog-patch.cjs を
   strata-desktop.exe と同じフォルダーに置きます。
3. Strata-Catalog.cmd を開き、A で適用、C で状態確認、R で元に戻します。
4. PATCHED と表示されたら Strata を起動してください。
別バージョンや改変済みの対象ファイルには適用できません。

Close Strata. Extract the two scripts beside strata-desktop.exe in the installed
or portable v0.20.0 folder. Run Strata-Catalog.cmd and choose A to apply,
C to check or R to restore. Restart Strata after PATCHED appears.
This changes one JavaScript file. It does not change model files, settings,
engines, the CLI or the original build record. Restore before validating
against that record. Reinstalling v0.20.0 will remove the fix.

host/dist/assets/ModelRun-QgPvEbdI.js SHA-256
ORIGINAL 5cc2eba7e6f5b12ba1c89c1e89463d0d8c4e498269beab45e232417437b8f9d0
PATCHED  59904ea6fc69b89f7a2391114995cfe8db4e3350a329db6998d9ded0381a89ad
