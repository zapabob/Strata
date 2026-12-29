# Muse and DeepSeek V4.1 Engram

The default launch makes no Engram network requests. A saved choice of
`hf-q8` persists across restarts. Select **Off** and reload to disable it.
The model server can see the requested row addresses and their timing.
These depend on input tokens. Use a local table for sensitive inputs.

## Choosing a source

On Windows, open the model's serving settings and choose **DSV4.1 Engram
source**. A local table and HF range reads are mutually exclusive.

- Muse-Glimmer needs a trained mHC-Q8 correction adapter compatible with
  this checkpoint and a Q4D4 map for its tokenizer. The map can be embedded
  in the adapter. Use one parallel slot. Keep the image projector selected.
- Direct DeepSeek V4.1 1214 GGUF uses its own Engram metadata. It needs
  the matching table geometry for layers 1 and 14. The native binary
  accepts `--engram hf:dsv41-1214-q8` for the pinned source.
- GLM and Qwen paths retain their local table formats. An arbitrary
  DeepSeek table cannot substitute for a model's own PLE projections.
  A tokenizer map does not supply those projections.

Equivalent options to add to a configured `strata launch` command are

```text
--family glimmer --parallel 1 --engram-dtype hf-q8 --engram-corr "model-mhc.gguf" --q4d4-map "muse.q4d4"
```

To work offline, replace `--engram-dtype hf-q8` with
`--engram-dtype q8 --dsv41-shard3 "local.gguf_file"`. Use
`--engram-dtype off` to ignore saved adapter and map paths.

HF reads use the [pinned Q8_0 table](https://huggingface.co/unsloth/DeepSeek-V4.1-Flash-1214-GGUF/tree/d84dcdef7b153330554f89c54070152486b12b8f/engram).
The reader checks the initial 192 bytes and the total length in the range
response. It requests 272 bytes per uncached row. A lookup can need 48
rows, or 13,056 payload bytes, excluding redirects and network headers.
The client refuses whole-file responses. The header check does not
authenticate the entire tensor. Cold lookups can be slow.

## Checking a map

Supply a local Muse GGUF and a DeepSeek pack with `engram.bin` and
`tokenizer/`. From the repository root with the Windows C++20
developer tools, set `MUSE`, `PACK` and `BUILD` to paths, with an existing
private build directory. These commands run offline.

```bat
python -B tools/evolution/build_muse_to_ds4_q4d4.py --muse-gguf "%MUSE%" --ds4-pack "%PACK%" --out "%BUILD%\muse.q4d4"
cl /std:c++20 /EHsc /utf-8 /O2 /Iengine\include engine\tests\engram_bridge_test.cpp /Fe"%BUILD%\bridge.exe" /Fo"%BUILD%\bridge.obj"
python -B engine/tests/engram_bridge_compare.py "%BUILD%\bridge.exe" "%BUILD%\muse.q4d4" "%MUSE%" "%PACK%" "%BUILD%\compare.json"
cl /std:c++20 /EHsc /utf-8 /O2 /Iengine\include engine\tests\engram_range_test.cpp /Fe"%BUILD%\range.exe" /Fo"%BUILD%\range.obj"
"%BUILD%\range.exe"
```

The reference tokenizes a causal suffix of up to eight Muse tokens with
DeepSeek BPE after clearing text at a special token. It compares the last
compressed token and every hash row, including abstention on incomplete
UTF-8. This bounded context can differ from retokenizing the entire history.
A successful test says nothing about the accuracy of a trained adapter.
