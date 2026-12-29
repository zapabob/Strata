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
cl /nologo /MD /EHsc /std:c++20 /utf-8 /O2 /fp:precise /W4 /I"%O%" "%T%fp64_gguf_test.cpp" /Fe"%O%\preflight.exe" /Fo"%O%\preflight.obj" || exit /b 1
"%O%\preflight.exe" || exit /b 1
"%CUDA_PATH%\bin\nvcc.exe" -std=c++20 --expt-relaxed-constexpr -Xcompiler="/utf-8 /MD /EHsc /O2" -I"%E%\include" -DSTRATA_HAVE_UNIVERSAL_CUDA=1 -DSTRATA_Q6K_EXPERTS=1 -DSTRATA_RTX30_CUDA=1 -DSTRATA_VERIFY_MAX_T=8 -DNDEBUG -gencode arch=compute_86,code=sm_86 -gencode arch=compute_120,code=sm_120 -c "%E%\src\universal_gguf\universal_quant_cuda.cu" -o "%O%\quant.obj" || exit /b 1
cl /nologo /MD /EHsc /std:c++20 /utf-8 /O2 /fp:precise /W4 /DNOMINMAX /I"%CUDA_PATH%\include" /I"%O%" /I"%E%\include" "%T%fp64_samples.cpp" /Fe"%O%\sampled.exe" /Fo"%O%\sampled.obj" /link /LIBPATH:"%CUDA_PATH%\lib\x64" "%O%\quant.obj" cudart.lib cublas.lib cudadevrt.lib || exit /b 1
exit /b 0
