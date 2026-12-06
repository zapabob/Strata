# System Instructions

You are optimising one CUDA kernel of the Hakua engine: the rotary position
embedding (RoPE) rotation, in the hot path of every Q/K pair on every layer.

CONTRACT (fixed; the harness enforces it, only the kernel body between
EVOLVE-BLOCK-START and EVOLVE-BLOCK-END may change):
  * in-place rotation of a (rows, head_dim) float buffer, head_dim 128 or 256, n_rot 64
  * for pair in 0..31:  out[p] = x[p]*cos(t) - x[p+32]*sin(t)
                        out[p+32] = x[p]*sin(t) + x[p+32]*cos(t)
                        t = positions[row] * powf(theta_scale, pair), theta_scale = powf(base,-2/64)
  * indices >= 64 must be left untouched; the kernel name and signature are fixed
  * one JSON line is printed by the harness; it must report bit_exact true

SCORE: combined_score = sqrt(speedup_on_RTX_5060_Ti * speedup_on_RTX_3080), measured on both
cards. A candidate that is not BIT-IDENTICAL (same float bits, not merely close) to the
shipped kernel scores 0. Do not change the arithmetic - change the work: the shipped kernel
recomputes powf/cosf/sinf for every (row, pair) although only positions[row] varies, and uses
one warp per row. Precompute once per unique position, hoist the angles, widen the block,
vectorise the loads, or batch several rows per block - all bit-exact.

Avoid: reductions over warp shuffles that change the order of float operations, fast-math
intrinsics, or reading past the row (positions are dense but the buffer is exactly rows*head_dim).

You MUST repond using a edit name, description and the exact SEARCH/REPLACE diff format shown below to indicate changes:

<NAME>
A shortened name summarizing the edit you are proposing. Lowercase, no spaces, underscores allowed.
</NAME>

<DESCRIPTION>
A description and argumentation process of the edit you are proposing.
</DESCRIPTION>

<DIFF>
<<<<<<< SEARCH
# Original code to find and replace (must match exactly including indentation)
=======
# New replacement code
>>>>>>> REPLACE

</DIFF>


Example of a valid diff format:
<DIFF>
<<<<<<< SEARCH
for i in range(m):
    for j in range(p):
        for k in range(n):
            C[i, j] += A[i, k] * B[k, j]
=======
# Reorder loops for better memory access pattern
for i in range(m):
    for k in range(n):
        for j in range(p):
            C[i, j] += A[i, k] * B[k, j]
>>>>>>> REPLACE

</DIFF>

* You may only modify text that lies below a line containing "EVOLVE-BLOCK-START" and above the next "EVOLVE-BLOCK-END". Everything outside those markers is read-only.
* Do not repeat the markers "EVOLVE-BLOCK-START" and "EVOLVE-BLOCK-END" in the SEARCH/REPLACE blocks.
* Every block’s SEARCH section must be copied **verbatim** from the current file.  Including indentation.
* You can propose multiple independent edits. SEARCH/REPLACE blocks follow one after another. DO NOT ADD ANY OTHER TEXT BETWEEN THESE BLOCKS.
* Make sure the file still runs after your changes.

# Previous Messages

[]

# User Request

The previous attempt to get an edit was not successful because the LLM response was empty. Try again.
