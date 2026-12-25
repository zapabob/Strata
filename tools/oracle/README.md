# Hakua / Strata Cleanroom Oracle Reference Suite (`tools/oracle`)

Deterministic FP64/FP32 golden reference implementations and catalog contracts for **every engine** in upstream Strata (`Niko1221/Strata` v0.2.42) and Hakua's custom catalog (`v0.14.2`).

Zero external ML framework dependencies (pure Python 3.12 + NumPy) and 100% cleanroom.

## Engine-to-Oracle Coverage Map

| Engine / Component | Catalog Source | Model Families | Oracle Modules |
| --- | --- | --- | --- |
| `strata-engine` (`flash_next`) | Upstream | Qwen3.8-Flash-Next, Qwen3.6 / Ornith-1.5 | `gsq_rco`, `dflash2`, `flash_attention4`, `qsa`, `engines_extra` (GDN) |
| `strata-q4-lite` (`q4_lite`) | Upstream | Qwen4-35B-A3B | `gsq_rco`, `dflash2`, `mtp`, `flash_attention4` |
| `strata-glimmer` (`glimmer`) | Upstream + Custom | Muse-Glimmer 1.5 30B, CHiPS Abliterated `UD-IQ4_XS` | `chips`, `gsq_rco`, `dflash2`, `flash_attention4`, `engines_extra` (Sigmoid-MoE) |
| `strata-dsv41` (`dsv41`) | Upstream | DeepSeek-V4.1-Flash-1214 (5-shard GSQ-RCO) | `gsq_rco`, `dsa` (MLA + Lightning Indexer), `mtp`, `flash_attention4`, `engines_extra` (mHC, Sigmoid-MoE) |
| `strata-nemochonk` (`nemochonk`) | Upstream | NemoChonk-Nano-95B-A7B (5 official GSQ-RCO + `IQ1_S`) | `gsq_rco`, `mtp`, `flash_attention4` |
| `strata-inkling` (`inkling2`) | Upstream | Inkling 2 Mini (`.strata v1.1` looped MoE) | `loop` (entropy guard), `engines_extra` (PQ2), `flash_attention4` |
| `strata-hy4` (`hy4`) | Upstream | Tencent Hy4-Flash | `flash_attention4`, `qsa` |
| `strata-ling32` (`ling32`) | Upstream | Ling-3.2-Air | `mtp`, `flash_attention4`, `engines_extra` (Sigmoid-MoE) |
| `strata-glm54` (`glm-loop`) | Hakua Custom | GLM-5.4 (`AtomicChat/GLM-5.4-Uncensored-GSQ-RCO-GGUF`) | `gsq_rco`, `dsa`, `loop` (`glm-loop`), `mtp`, `dflash2`, `flash_attention4`, `engines_extra` (Sigmoid-MoE) |
| `strata-q38` (`qwen38_dense`) | Hakua Custom | Qwen3.8 Dense (Spin8 KV) | `engines_extra` (Spin8 KV), `flash_attention4`, `qsa` |
| `strata-ergo` (`ergo`) | Hakua Custom | Amazon-FMR / Ergo | `flash_attention4`, `qsa` |
| `strata-universal` (`universal`) | Hakua Custom | Arbitrary HF Hub GGUF / Safetensors | `catalog` (HF/GGUF inspector), `engines_extra` (4-layer block, GDN, Mamba-2), `parity` |

## Quick CLI Usage

```sh
# List all upstream + Hakua custom catalog entries
python -m tools.oracle list

# Filter by feature (gsq_rco, dflash2, mtp, qsa, dsa, loop, fa4, chips)
python -m tools.oracle list --feature dsa

# Inspect a specific model family's HF Hub repos & oracle contract
python -m tools.oracle show muse-glimmer-1.5-30b

# Classify any Hugging Face Hub config.json or local GGUF file
python -m tools.oracle inspect-hf path/to/config.json
python -m tools.oracle inspect-gguf path/to/model.gguf

# Cross-quant & mixed-quant comparison (verifies identical tokenizer first!)
python -m tools.oracle compare-quant --ref model-Q8_0.gguf --cand model-GSQ-RCO-IQ1_M.gguf
python -m tools.oracle compare-quant --ref model-Q8_0.gguf --cand model-CHiPS-UD-IQ4_XS.gguf --ref-logits ref.npy --cand-logits cand.npy

# Run all algorithmic oracle self-tests
python -m tools.oracle selftest
```

## Native Reference Implementations (`tools/oracle/native/`)

For engine authors porting kernels to C11, C++20, or CUDA 13.5 + Tensor Core (`sm_86` Ampere / `sm_120` Blackwell):

| File | Standard / Target | What it verifies |
| --- | --- | --- |
| `native/oracle_c11.h`, `native/oracle_c11.c` | ISO C11 (zero deps) | Walsh-Hadamard RCO, GSQ4_XS quant/dequant/fused `vec_dot`, RMSNorm, QSA top-k (`qsa_indexer.cuh`), DSA Lightning Indexer, FlashAttention-4 online-softmax tiled vs exact FP64, CHiPS rank-1 orthogonalization |
| `native/oracle_cpp20.hpp`, `native/oracle_cpp20_main.cpp` | ISO C++20 (`std::span`) | Absorbed vs unabsorbed MLA equivalence, DFlash-2/MTP greedy verification, `glm-loop` / `inkling2` entropy guard, mHC Sinkhorn-Knopp, C11 cross-check |
| `native/oracle_cuda135_tc.cu` | CUDA 13.5 + Tensor Core (`wmma` 16×16×16, `sm_86`/`sm_120`) | WMMA FP16→FP32 & BF16→FP32 GEMM, online-softmax FA4 kernel, warp-shuffle GSQ-RCO fused GEMV, DSA Lightning Indexer — verified against C11 FP64 on every detected GPU |

```sh
cmake -S tools/oracle/native -B build-oracle-native -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_CUDA_ARCHITECTURES=86;120"
cmake --build build-oracle-native --parallel 8
./build-oracle-native/strata-oracle-cpp20
./build-oracle-native/strata-oracle-cuda135-tc
```

## Running the Test Suite

```sh
python -m unittest tools/oracle/test_oracle.py -v
```
