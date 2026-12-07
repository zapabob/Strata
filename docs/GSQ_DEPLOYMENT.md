# Qwen4-35B-A3B GSQ-RCO IQ3_S (trunk40, two GPUs)

This page is for people who want to run the GSQ-RCO IQ3_S build of the refusal-ablated
Qwen4-35B-A3B ("Uncensored") on a two-GPU Windows PC with this fork, and for people who
prepare its files by hand. The model family is described in [QWEN4_35B.md](QWEN4_35B.md);
this page is the deployment recipe and the numbers measured on the PC that runs it.

In plain words: the engine does not read the model's one big GGUF. It reads the 40 working
layers from a split file (`trunk40`), reads the routed experts straight out of that file
(`--mmap-experts`), and takes the n-gram (PLE) table from a second file. The GSQ-RCO quant
stores its experts in 2-3-bit IQ formats, so the engine must be the **GSQ build** that has
GPU kernels for them. The generic q4_lite build refuses the file at start (see
[The engine](#the-engine-the-gsq-build-only)).

## What you need

| File | Size | Role |
| --- | ---: | --- |
| `Qwen4-35B-A3B-GSQ-RCO-IQ3_S-trunk40.gguf` | 16,613,949,728 B (15.5 GB) | the 40 trunk layers; `--native` and `--native-dense-gguf`; the experts are read from it in place |
| `Qwen4-35B-A3B-ngram-IQ4_NL.gguf` | 11,520,258,240 B (10.73 GB) | the PLE n-gram table; `--ple-gguf` |
| `expert-profile-40x256.bin` | 81,944 B | the uniform 40-layer x 256-expert profile; `--expert-profile` |
| `qwen4_lang_guard_ja_code_friendly.f32` | 993,280 B | the language guard; `--logit-bias-file` |
| the pack (iq_pack output) | `dense.bin` 1.87 GB, `index.txt` (901 tensors), `native_experts.txt` (256 experts, 40 layers), `tokenizer/` | `--pack` |

Optional: the Uncensored control vector (`qwen4-35b-a3b-cvec-nht.gguf`, 321 KB), which the
measured config scales by 1.0, and the DFlash2 draft pack the serve wrapper's drafting
experiments used; the engine command line below drafts with prompt lookup
(`--suffix-draft 3`) only. Pictures are off.

The sizes are the deployed files on this PC (2026-12-07). Keep about 45 GB free while
preparing: the fused source file, the new trunk40 file and the pack exist at the same time.
`--ple-gguf` takes any GGUF that carries the `per_layer_token_embd` table: the original
fused file, or the separate `ngram-IQ4_NL.gguf` (the same IQ4_NL table the other builds
ship), which is what this deployment points at.

## Preparing the files by hand

From a repository checkout, with a Python that has `tqdm`:

1. **Split the fused GGUF.** `tools/evolution/qwen4_split_fast.py` (pinned at commit
   `7a0fab823`) streams the tensor payloads in 32 MiB chunks with no re-quantization,
   clears NTFS compression on the output, and produces the same trunk40 layout as
   `terminal/tools/qwen4_split_gguf.py`. The MTP block and the PLE table are dropped from
   the split; the trunk stays 40 layers.

   ```sh
   py -3 tools/evolution/qwen4_split_fast.py --gguf <fused GGUF> --out <trunk40.gguf>
   ```

   On success it prints one JSON line on stdout (logging goes to stderr):

   ```json
   {"sha256_pins": {"native_trunk40": "<hex>", "ple_source": "<hex>"}}
   ```

   The output pin is taken on the write path (every byte that reaches the file is hashed in
   flight), the source pin is one sequential read before any output byte is written. Record
   the line: any later check can re-verify both files against it. A nonzero exit or a
   raised error means no pins were produced.

2. **Pack it.** `--compat-bf16` is required, as for the other Qwen4 GGUFs. Do not pass
   `--experts-bin`: the engine reads the experts from the GGUF in place.

   ```sh
   py -3 terminal/tools/iq_pack.py --gguf <trunk40.gguf> --out <pack> --compat-bf16
   ```

   This deployment's pack is `H:\Strata\packs\qwen4-gsq-iq3s` (`index.txt`, `dense.bin`,
   `native_experts.txt`, `conversions.json`, `compat-bf16.json`, `tokenizer/`).

3. **Write the expert profile.** A neutral uniform profile is enough to start:

   ```sh
   py -3 terminal/tools/make_profile.py --no-base --n-expert 256 --n-layer 40 \
      --out expert-profile-40x256.bin
   ```

4. **Build the language guard.** `tools/evolution/qwen4_lang_guard.py` classifies all
   248,320 vocabulary tokens and writes the bias tables (`ja_code_friendly`,
   `ja_balanced`, `ja_strict`). Each `.f32` is one float per token
   (993,280 B = 248,320 x 4).

   ```sh
   py -3 tools/evolution/qwen4_lang_guard.py --gguf <fused GGUF> --out-dir <dir>
   ```

   `ja_code_friendly` (the default here) hard-blocks non-JIS kanji and Chinese-exclusive
   words and mildly penalizes English prose while leaving code identifiers alone. Switch
   the flag to `ja_strict` for pure Japanese prose.

5. **Check the tokenizer.** The pack's `tokenizer/` must hold a working chat template. A
   truncated `chat_template.jinja` kills the server at start with a
   `jinja2.TemplateSyntaxError` (this happened twice during the deployment; the fix was
   replacing the template with the model's working one). If the server dies right after the
   engine has loaded, look there first.

## The engine: the GSQ build only

The generic q4_lite engine has no GPU kernels for the GSQ expert formats. It refuses the
model before anything is allocated, with one line naming the types:

```text
strata generate: layer N's experts are IQ2_XXS/IQ2_S (ggml types ..), which this engine has no GPU kernels for
```

The GSQ build (`strata-gsq-iq3s.exe`) adds the IQ2/IQ3 expert kernels and the language
guard. On this PC it is installed as the q4_lite shape component's program at
`%LOCALAPPDATA%\Strata\components\shapes\q4_lite\engine\0.11.9-windows-x86_64-cuda-cuda13\`
(CUDA 13.5, `sm_86;sm_120`, engine stamp 0.1.75.0; the component's previous `strata.exe`
and `strata-q4-lite.exe` were replaced by it, the old binaries kept as `.pre-gsq.bak`).
The build is local and unsigned; the component install accepted it the way it accepts any
locally built shape engine.

## Starting it

Two ways, both on this deployment:

- **Run config.** The install folder (`%LOCALAPPDATA%\Strata\install`) holds
  `strata-qwen4-gsq-rco-iq3s-uncensored.json` with launchers (`run .bat`, a CLI `.ps1`)
  beside it. Start it from the app, or hand the config to `strata.py serve`.
- **The app's model list.** The Qwen4 group shows the GSQ entry
  ("Qwen4-35B-A3B GSQ-RCO IQ3_S Uncensored"); clicking it installs the shape and starts the
  config above. The app also keeps an API connection, "GSQ-RCO IQ3_S (local)",
  `http://127.0.0.1:8080/v1` (OpenAI chat), for anything that speaks that protocol.

The measured run config (paths as deployed; the log sits beside it in the install folder):

```json
{
  "exe": "...\\components\\shapes\\q4_lite\\engine\\0.11.9-windows-x86_64-cuda-cuda13\\strata-gsq-iq3s.exe",
  "args": [
    "--pack", "H:\\Strata\\packs\\qwen4-gsq-iq3s",
    "--native", "C:\\Strata\\models\\qwen4-gsq-rco-iq3s\\Qwen4-35B-A3B-GSQ-RCO-IQ3_S-trunk40.gguf",
    "--native-dense-gguf", "C:\\Strata\\models\\qwen4-gsq-rco-iq3s\\Qwen4-35B-A3B-GSQ-RCO-IQ3_S-trunk40.gguf",
    "--ple-gguf", "H:\\Strata\\models\\qwen4-gsq-rco-iq3s\\ngram\\Qwen4-35B-A3B-ngram-IQ4_NL.gguf",
    "--expert-profile", "C:\\Strata\\models\\qwen4-gsq-rco-iq3s\\expert-profile-40x256.bin",
    "--logit-bias-file", "H:\\Strata\\packs\\lang-guard\\qwen4_lang_guard_ja_code_friendly.f32",
    "--control-vector-scaled", "C:\\Strata\\models\\qwen4-gsq-rco-iq3s\\qwen4-35b-a3b-cvec-nht.gguf:1.0",
    "--cvec-mode", "project", "--control-vector-layer-range", "1", "39",
    "--gpu", "0,1", "--layer-split", "auto", "--trim-stage-weights",
    "--kv", "int8", "--ple-io", "mmap",
    "--prefill", "4096", "--spec", "4", "--suffix-draft", "3",
    "--max-context", "131072",
    "--mmap-experts", "--host-core", "sibling", "--aux-cpus", "auto"
  ],
  "tokenizer": "H:\\Strata\\packs\\qwen4-gsq-iq3s\\tokenizer",
  "port": 8080, "parallel": 1, "layer_split": "auto",
  "sampling": {"temperature": 0.6, "top_p": 0.9, "top_k": 20},
  "env": {
    "STRATA_HC_Q8": "1", "STRATA_PREFILL_CPU_SHARE": "0",
    "STRATA_ARENA_RAM_WAIT_S": "0",
    "STRATA_LOGIT_BIAS_FILE": "H:\\Strata\\packs\\lang-guard\\qwen4_lang_guard_ja_code_friendly.f32",
    "STRATA_VRAM_FREE": "device"
  },
  "custom": true,
  "base_family": "qwen4exp_q4_lite",
  "base_model": "qwen4-35b-q4_k_m",
  "display_name": "Qwen4-35B-A3B GSQ-RCO IQ3_S Uncensored"
}
```

What the pieces do:

- `--mmap-experts` reads the experts from the trunk40 file in place; with `auto` layer
  split the engine fills each card's expert cache as far as VRAM allows (6,144 slots /
  7.10 GiB on the 5060 Ti, 3,930 slots / 4.91 GiB on the 3080 in the measured run) and
  streams the rest. `STRATA_VRAM_FREE=device` makes it trust NVML's free-VRAM report.
- `--kv int8` with `--max-context 131072` is the 131K context; `--kv-resident N` streams
  the KV tail from RAM instead when you add it.
- `--logit-bias-file` (or the `STRATA_LOGIT_BIAS_FILE` env) applies the language guard
  inside the GPU sampling kernel: one f32 vector over the 248,320-token vocabulary added
  per token.
- If you write a run config by hand, keep `custom: true`, `base_family`,
  `base_model` and `display_name` on it: without them the app's version dropdown does not
  list the model (fixed for the four deployed configs in 0.11.9).

Check it is up with `curl http://127.0.0.1:8080/health`, then point your app at
`http://127.0.0.1:8080/v1` (any API key).

## Speed (measured)

**Measured on:** Windows 11, 6-core/12-thread CPU (AVX2/AVX-VNNI), 48 GB RAM, GPU 0
RTX 5060 Ti 16 GB (`sm_120`) + GPU 1 RTX 3080 10 GB (`sm_86`), the `strata-gsq-iq3s.exe`
build described above, the run config in this page (131K context, int8 KV, control vector
on, Japanese guard on), 2026-12-07, one request at a time. Single-run numbers recorded in
`_docs/2026-12-06_release-0117-qwen4-panels_Codex.md` (addenda 12 and 19); the standard
bench suite was not run on this model.

| What | Number |
| --- | ---: |
| Prompt processing | 1,003.9 tok/s (3,937-token input, 3,921.8 ms) |
| Decode, short prompt | 117.21 tok/s (expert-cache hit 99.6%) |
| Decode, after a 4K input | 57.04 tok/s |
| Decode, first live chat turn | 44.6 tok/s |
| VRAM-resident experts | 10,074 of 10,240 (98.4%) |
| Language guard cost | < 0.01 ms per token |

Output quality was checked by hand: Japanese answers with no Traditional/Simplified
Chinese and no stray English. That is an observation, not a scored eval.

## Limits and cautions

- **One session at a time.** The run config keeps `parallel: 1`. The two mapped files, the
  expert arena and the KV cache already fill most of the 26 GB of VRAM across both cards
  and a large share of RAM.
- **131K is tight on the commit limit.** The full 131K config leaves about 2.4 GiB of
  commit headroom. Under memory pressure, lower `--max-context` to 65536 or grow the page
  file.
- **Repeated loads can fragment WDDM memory.** After several load/crash cycles in a day,
  even a clean 1.7 GB VRAM state failed 2.7-4.4 GiB `cudaMalloc`s on both cards; a PC
  restart cleared it. A failed load's VRAM comes back when the process exits (no leak), so
  retry after a restart rather than in place.
- **A GUI re-import re-runs setup.** Loading a custom entry through the app re-derives the
  config; the install step now keeps the custom exe and the tuned args (carry-over in
  setup), but if a fresh config loses `--gpu`, `--layer-split`, `--mmap-experts` or the
  language guard, copy them back from the measured config above.
- **The GSQ build is the whole component.** On this install it replaced the component's
  other programs; the plain Qwen4 GGUF builds run on it too. Keep the `.pre-gsq.bak`
  copies if you need the previous binaries back.

## Where the evidence lives

- `_docs/2026-12-06_release-0117-qwen4-panels_Codex.md` - the GSQ-RCO IQ3_S integration,
  the measured numbers (addenda 12, 19) and the load failures and their fixes
  (addenda 17-22, including the WDDM fragmentation record).
- `_docs/2026-12-06_Qwen4-35B-A3B_進化的最適化高速化_言語制御_GUI統合_Antigravity.md` -
  the language guard design and the two-GPU tuning that produced the config above.
- `_docs/2026-12-07_split_fast_sha256_pinning_OpenCode.md` - the splitter's SHA-256 pins
  and their tests.
