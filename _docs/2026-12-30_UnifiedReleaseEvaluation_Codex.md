# Windows 0.20.0 unified distribution and offline evaluation

## Requirement and decision
Preserve both geometry variants, avoid rebuilding after the interruption, and measure quality before selecting a default. The machine boot time was 21:24:24. No cause was established. Previous jobs were gone, neither native component receipt existed and the first teacher-forcing protocol was empty. Reused the two executables from bcf47328d41a68b294742d3a52662eb5e7026c8a without compiling or linking. The CUDA and host build used GPUCC for bundled Zstd, S2, normalization and entry kernels alongside GPUIR, NVCC and MSVC.

## Inputs and checks
C:/Dev/evidence246/{f,q} stores snapshots of Ninja history, compile logs, cache, graph, MSVC link responses and SHA-256 pins. The exported linkPlan and linkEvidence functions from tools/build_hakua_engine.mjs checked all 76 captured inputs per binary against the graph and actual SDK, CUDA and build files. The saved post-interruption hashes cannot establish a pre-interruption hash on their own. The original logs reached check_no_ggml successfully. C:/Dev/scan246.py streams cuobjdump -sass in 1 MiB chunks using tools/check_no_mmq.py patterns. Require completed device inspection for each binary before publishing.

## Evaluation
C:/Dev/ppl246c stores full traces and protocol inputs. Used tools/evolution/muse_compare.py PROMPTS at the engine commit, each non-empty proper prefix predicting its next fixed token. Use execute with --family muse-glimmer first, --serve --ctx 4096 --device 1 --qsa-index off --vram-budget-mib 10000 --ram-budget-mib 8192 --dump-logits, temperature 0, CUDA_DEVICE_ORDER=PCI_BUS_ID on RTX 5060 Ti with Muse-Glimmer-1.5-30B-CHiPS-Abliterated-UD-IQ4_XS.gguf. Both processes exited zero. Confirmed identical f.input and q.input, finite 28 x 202048 float32 values per file and SHA-256 8779C6A0F9765EB24ED39A9D714D23BAB129842A6DE4923E4220895510DDA7C6 for both traces.

Subtract the row maximum, evaluate log-sum-exp minus the target score in float64, then exponentiate the mean. Both mean NLL 3.821883196694376, PPL 45.6901709320558 and 11/28 correct next tokens. tools.evolution.muse_kl.compare in both directions yielded exact rows 28, mean and maximum KLD 0. Seven short probes establish parity on this sample only. No high-precision baseline or real Qwen4 weights were available. Previous run-to-run variation remains relevant.

The 95 cumulative prefix tokens took 83962.3 ms for Flash and 76555.2 ms for Q4 according to summed pp_ms. One sequential pass per configuration with concurrent disassembly cannot establish a speed win. No decode throughput conclusion follows from single-output requests. Retain existing selection pending repeated counterbalanced measurements on held-out data.

## Release changes and validation
The standalone 0.20.0 CLI in b90f came from another source revision. engine/src/glimmer/glimmer_cli.cpp delegates to the same strata_glimmer_serve function as the unified image route. Added windows-cuda135-unified to docs/data/release.json, tools/bump_hakua_product_version.py, tools/release/manual_windows_gate.py and .github/workflows/hakua-tag.yml. Keep the standalone profile available and check exact asset lists, both approvals, CLI contents, both native components and application pins. No approval flags were set. Added positive and rejection cases to tools/release/test_manual_windows_gate.py.

Run with PYTHONPATH=tools/release and PYTHONUTF8=1 using python -B -m unittest tools.release.test_manual_windows_gate tools.test_hakua_product_version. 46 passed and one skipped. The isolated archive workflow accepted the unified fixture and rejected its corrupted ZIP. Actual installation and release verification remain separate gates.
