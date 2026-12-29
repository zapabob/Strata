@echo off
rem Run inside an x64 MSVC Developer Prompt, with a CUDA 13.5 SDK, in a clean build directory.
setlocal
if "%~1"=="" (echo usage: fp64_build.cmd BUILD_DIR & exit /b 2)
set "T=%~dp0"
for %%P in ("%T%..\..") do set "E=%%~fP"
set "O=%~f1"
if not exist "%O%" mkdir "%O%" || exit /b 1
if not exist "%CUDA_PATH%\bin\nvcc.exe" exit /b 2
"%CUDA_PATH%\bin\nvcc.exe" --version || exit /b 1
python -B "%T%fp64_tables.py" "%O%" || exit /b 1
set "U=%E%\src\universal_gguf"
cmake "-DUQ_OUTPUT=%O%" -P "%U%\trellis_data.cmake" || exit /b 1
set "CC=cl /nologo /MD /TC /std:c11 /utf-8 /O2 /fp:precise /DSTRATA_UQ_TRELLIS=1 /DNDEBUG /c"
for %%S in (isa quant) do (
    %CC% /I"%O%" /I"%E%\include" "%U%\universal_cpu_%%S.c" /Fo"%O%\cpu_%%S.obj" || exit /b 1
)
%CC% /arch:AVX2 /I"%O%" /I"%E%\include" "%U%\universal_cpu_avx2.c" /Fo"%O%\cpu_avx2.obj" || exit /b 1
%CC% /arch:AVX512 /I"%O%" /I"%E%\include" "%U%\universal_cpu_avx512.c" /Fo"%O%\cpu_avx512.obj" || exit /b 1
cl /nologo /MD /EHsc /std:c++20 /utf-8 /O2 /fp:precise /W4 /I"%O%" "%T%fp64_gguf_test.cpp" /Fe"%O%\preflight.exe" /Fo"%O%\preflight.obj" || exit /b 1
"%O%\preflight.exe" || exit /b 1
"%CUDA_PATH%\bin\nvcc.exe" -std=c++20 --expt-relaxed-constexpr -Xcompiler="/utf-8 /MD /EHsc /O2" -I"%E%\include" -I"%O%" -DSTRATA_UQ_TRELLIS=1 -DSTRATA_HAVE_UNIVERSAL_CUDA=1 -DSTRATA_Q6K_EXPERTS=1 -DSTRATA_RTX30_CUDA=1 -DSTRATA_VERIFY_MAX_T=8 -DNDEBUG -gencode arch=compute_86,code=sm_86 -gencode arch=compute_120,code=sm_120 -c "%E%\src\universal_gguf\universal_quant_cuda.cu" -o "%O%\quant.obj" || exit /b 1
cl /nologo /MD /EHsc /std:c++20 /utf-8 /O2 /fp:precise /W4 /DNOMINMAX /I"%CUDA_PATH%\include" /I"%O%" /I"%E%\include" "%T%fp64_samples.cpp" /Fe"%O%\sampled.exe" /Fo"%O%\sampled.obj" /link /LIBPATH:"%CUDA_PATH%\lib\x64" "%O%\quant.obj" "%O%\cpu_isa.obj" "%O%\cpu_quant.obj" "%O%\cpu_avx2.obj" "%O%\cpu_avx512.obj" cudart.lib cublas.lib cudadevrt.lib || exit /b 1
exit /b 0
