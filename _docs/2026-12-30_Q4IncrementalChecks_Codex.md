# Q4 and incremental build checks

## Requirement and scope
Check the official Qwen4 .strata integration and existing fork capabilities with 12-way incremental builds. Official 60ae5d102 and this fork use the same geometry module. On CUDA STRATA_Q4S=ON activates the Q4S route for q4_lite only. C:/Dev/q4diag246/check.cmd reproduced the two configurations from the upstream module and headers. The status-message feature request is https://github.com/Niko1221/Strata/issues/12531. The configure check was run by Codex, as disclosed there.

## Verification
- Use the already-built r246q strata_kernels_cpu.lib, strata_quant.lib and strata_zstd_dec.lib plus its geometry header. C:/Dev/q4oracle246/run.cmd compiles the existing q4_lite_gguf_test and q4s_layout_cpu_test using the Q4 compilation flags. The GGUF synthetic header check had zero failures. All eight S_K codes had 0-ULP error with default settings and again with STRATA_FORCE_AVX2=1, STRATA_FORCE_ISA=sse and STRATA_POOL_DEP=0 separately.
- In a separate build directory C:/Dev/q4oracle246/build, cmake --build . --parallel 12 and ctest -j 12 --output-on-failure ran the existing GGUF, family, MTP, Inkling and Q4 tests. Observed Ninja -j 12. All 12 passed in 20.51 seconds. Re-running the build reported no work. See the parent directory CMakeLists.txt, build.log, ctest.log and incremental.log. No test sources were replaced.
- Existing Flash and Q4 Ninja processes started with -j 2. Avoid a concurrent writer in either tree. The subsequent strata-glimmer step in C:/Dev/r246.cmd now requests --parallel 12. Verify the native package and device behaviour separately. This CPU test set does not establish live Qwen4 generation.
