# Installed Strata goal recovery and voxel pagoda

The 27 November 2026 local update applied the goal recovery fix to the installed Strata 0.8.3 Host. The web build matched the installed source and public asset inventory except for the goal fix. The application package version, installed engine and normal user profile were preserved. Three Host modules and the compiled Goal Bar changed. The original dist directory and the exact-byte backup recorded in the installation receipt provide rollback. Close Strata before restoring those files.

The implementation start, application, common engineering and security SOPs informed the work. The debugging skill guided fault isolation. The installed checks use the repository's existing Playwright and isolated WebView2 approach. The local evidence directory contains deploy.mjs, run-native.py, gui-voxel.mjs and verify-voxel-in-installed-preview.mjs.

The RTX 5060 Ti trial ran SC117 Inkling 2 Mini SQ-10 through a local Strata CUDA server at 24,576 context tokens, with 6 GiB allocated to GPU Experts and 4 GiB to RAM Experts. The test explicitly selected the first write tool and set a 400-token budget. The native backend returned length with an unfinished write and no file on disk. The installed GUI automatically started round 2. The model wrote pagoda.html, read it back, marked the same goal complete and returned its final response. The installed goal API independently reported complete at round 2.

The model supplied the geometry and layout. The reusable WebGL fixture supplied voxel drawing, ambient shading and camera controls. Inlining the fixture produced a standalone offline HTML with the model's geometry unchanged. The renderer counted 25,305 unique voxels and 14,458 exposed faces. Five roof groups narrowed in both horizontal dimensions as their elevation rose. Orbit, zoom and reset changed or restored the actual rendered image. The standalone renderer and the installed WebView2 sidebar preview recorded zero page errors.

An earlier run automatically resumed and then stopped at the VRAM floor. A separate flat draft rendered while its goal was paused when the bounded runtime ended. The initial 3D draft failed on a half-integer coordinate. The final raw page could not load a sibling script inside the app's sidebar sandbox. Inlining the renderer resolved that preview error. Both the original model file and the single-file bundle are retained.

The accepted run recorded a device-wide peak of 11.14 GiB and a minimum free VRAM of 4.79 GiB. Its inference process and Expert spool file were cleaned up. This local trial was inspired by the public Pagoda Bench. It used a supplied rendering API and measured the workflow and visual result. The official score, animation and frame-rate targets were outside this trial. Apex remained interrupted.

The evidence root is `H:/Strata/evidence/pagoda-goal-installed-20261127`. The final generation and installed preview are recorded in `run-09/gui-03`.
