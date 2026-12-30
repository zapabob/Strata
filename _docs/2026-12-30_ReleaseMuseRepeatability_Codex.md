# 0.20.0 candidate — Muse repeatability

## Scope and decision
Compare Glimmer embedded in both unified geometries against the earlier dual-GPU run before packaging. Build definitions differ, including STRATA_KV_FP8 and STRATA_HAVE_Q4S. Retain both geometry builds. A score difference also occurred between two runs of the same executable on the same GPU. The evidence does not identify a causal compiler flag.

## Inputs and commands
Only this log and local test outputs plus the ignored desktop staging copy changed in this step. From C:/Dev, use CUDA_DEVICE_ORDER=PCI_BUS_ID and a fresh working directory for each trial. Use r246f/strata.exe or r246q/strata.exe with these arguments on RTX 5060 Ti.

    --family muse-glimmer --model C:/Dev/Strata-data/models/glimmer/Muse-Glimmer-1.5-30B-CHiPS-Abliterated-UD-IQ4_XS.gguf --tokens 3,1,4 --n 2 --device 1 --qsa-index off --vram-budget-mib 10000 --ram-budget-mib 8192 --nvme-dir . --dump-logits out.bin

RTX 3080 used device 0 and budgets 7200 and 10240 MiB. Compare using tools.oracle.parity, Get-FileHash and numpy.count_nonzero. See C:/Dev/{flashinfer246,q4infer246,flashinfer86-246,flashinfer2-246}/model.log and corresponding out.bin. JSON reports are in C:/Dev/*infer*-parity.json.

## Verification
All generated token IDs 13266, 197. The first Flash trial on 5060 Ti produced SHA256 80710826C0CEA994802F8F608A56F49EA20FD76072CFF36DF920BBD1CF2C01BC. The repeat, Q4 geometry on 5060 Ti, Flash on 3080 and both earlier reference trials produced DC4ED7C3B2FDD028D6783998B88990A3277DFF8B3358C99A4765E37CA7DEF85B. Initial Flash versus repeat differed in 202047 of 202048 scores. KL 0.0007335213492471798, top1 1, top100 Jaccard 0.9801980198019802, max absolute difference 0.3374812602996826. Passed thresholds KL <= 0.001, top1 1 and Jaccard >= 0.95.

Verified desktop Harness 0.2.1-alpha.3 (14 patches, Strata layer 0.4.0) with node app/desktop/scripts/prepare-harness-bundle.mjs. Staged shell in app/desktop/src-tauri/target/release using Copy-Item. SHA256 4806B6EA3A26767939452037B91A9E1D41613E82FCB136481FB5DD94869D638B before and after.

## Limits and follow-up
Two-token smoke test only. No guarantee of bit determinism or real Qwen4 weights coverage. Investigate run-to-run variation separately. Require binary scans and installer validation before distribution.

## Glimmer archive comparison
engine/src/glimmer/CMakeLists.txt lines 482-488 already build a static strata_glimmer_serve library shared by embedded and standalone targets within a single geometry. The two build trees compiled it separately. Get-FileHash showed different archive hashes (321BF657... and 5B1F220E...). For each of 14 object pairs under glimmer/CMakeFiles/strata_glimmer_serve.dir, a Python struct COFF section comparison found equal file sizes and observed raw section differences only in .debug$S, .debug$T and .chks64. No references to STRATA_HAVE_Q4S, STRATA_KV_FP8, STRATA_Q4_OPT, STRATA_Q4_PLE_BATCH_BUILD or STRATA_WITH_LOOP were found in 85 local dependency paths inspected using ninja -t deps. This does not prove archive interchangeability across toolchains or validate relocations. Consider sharing the target across geometries in a future configuration, including provenance checks and relink tests. No binaries were substituted.
