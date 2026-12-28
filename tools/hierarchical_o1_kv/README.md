# Hakua Cleanroom MIT Total-O(1) Hierarchical KV-Cache (C++20 + Julietta + CUDA 13.5)

This research prototype uses bounded hot, tile, anchor, vault and cold storage.
The measured VRAM delta compares the endpoints of a synthetic rebase run.
The executable tests a resident GPU snapshot. Cold selection is exercised on the host.

## Attention contract

Supply Q and K rotated by position minus the current epoch. The host restores the
common epoch rotation and keeps the physical phase in its attention records.
Only search features use content coordinates. A GPU rebase rotates resident
Q, K and key slopes together and leaves values unchanged.

Successful pins bypass staging. On a miss or rejection the entry remains
individually readable until the fourth entry commits an affine tile. Search
anchors carry no attention weight. Deletion, replacement and sparse selection
can discard mass. The proof model counts admissions before such losses and
provides a separate accounting lemma for recorded drops.

## Build & Run (Windows, CUDA 13.5 + MSVC C++20)

```cmd
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
cl /nologo /std:c++20 /W4 /WX /utf-8 /EHsc /O2 tools\hierarchical_o1_kv\test_p0.cpp /Fe:p0cpu.exe
p0cpu.exe
python -B -m unittest tools.oracle.test_oracle
nvcc -Xcompiler /utf-8 -std=c++20 -O2 -gencode arch=compute_86,code=sm_86 -gencode arch=compute_120,code=sm_120 ^
  tools\hierarchical_o1_kv\hakua_o1_kv_cuda.cu -o hakua_o1_kv_test.exe
hakua_o1_kv_test.exe
```

Run these commands at the repository root. For the proofs, copy the P0 and Walls sources
to a scratch directory and run `lean P0.lean`, `rocq compile -q P0.v`,
`lean Walls.lean` and `rocq compile -q Walls.v` there.
Inspect the printed assumptions. The [finite-state KV note](https://doi.org/10.5281/zenodo.25702361)
discusses the exact-recall lower bound and streaming construction separately.
