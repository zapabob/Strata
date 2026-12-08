#!/usr/bin/env python3
"""Extract production CUDA source verbatim for focused host/device regressions.

No generated copy is checked in. A missing source marker is a hard failure.
"""
import argparse
from pathlib import Path

root = Path(__file__).resolve().parents[2]
source = root / 'engine/src/kernels/cuda/qsa_select.cu'
p = argparse.ArgumentParser()
p.add_argument('mode', choices=['host', 'device'])
p.add_argument('output', type=Path)
a = p.parse_args()
s = source.read_text()
if a.mode == 'host':
    begin = s.index('// PHOTON_SCALAR_HELPERS_BEGIN')
    end = s.index('// PHOTON_SCALAR_HELPERS_END', begin)
    extracted = s[begin:end]
else:
    # Include the real baseline arithmetic and radix selector, and the full real
    # PHOTON implementation, including its public API and launch dimensions.
    baseline_begin = s.index('__device__ __forceinline__ uint32_t order_key(')
    baseline_end = s.index('// ---- QSA select on tensor cores', baseline_begin)
    photon_begin = s.index('#if !defined(__HIPCC__)', s.index('// ---- PHOTON ('))
    photon_end = s.index('#endif  // !__HIPCC__', photon_begin) + len('#endif  // !__HIPCC__')
    extracted = '''#include <cuda_runtime.h>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstdlib>
// This partial patch bundle omits qsa.hpp. These test-only fixtures provide
// the four fields used by the extracted kernels; they are not an ABI test.
namespace strata::kernels {
enum { kStepPos=0, kStepNKv=1, kStepNBid=2, kStepWidth=3, kStepCount=4 };
struct QsaShapes { int idx_dim=128, idx_n_head=4, idx_block=4; };
namespace {
constexpr int IDX_DIM = 128, IDX_HEADS = 4, R = 4;
constexpr int SCORE_WARPS = 8, TOPK_T = 256;
'''
    extracted += s[baseline_begin:baseline_end]
    extracted += '\n} // anonymous namespace\n' + s[photon_begin:photon_end]
    extracted += '\n} // namespace strata::kernels\n'
a.output.parent.mkdir(parents=True, exist_ok=True)
a.output.write_text('// Generated verbatim from ' + str(source) + '\n' + extracted)
print(a.output)
