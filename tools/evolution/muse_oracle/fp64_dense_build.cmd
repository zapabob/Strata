@echo off
rem From an x64 Visual Studio developer shell with CUDA 13.5 on PATH.
setlocal
if "%~1"=="" (echo usage: fp64_dense_build.cmd NEW_DIRECTORY & exit /b 2)
set "S=%~dp0"
set "B=%~f1"
if exist "%B%" (echo Choose a fresh build directory & exit /b 2)
if not exist "%CUDA_PATH%\bin\nvcc.exe" exit /b 2
mkdir "%B%" || exit /b 1
"%CUDA_PATH%\bin\nvcc.exe" --version || exit /b 1
python -B "%S%..\..\..\engine\tests\muse_glimmer\fp64_tables.py" "%B%" || exit /b 1
set "HOST=cl /nologo /std:c++20 /MD /utf-8 /EHsc /fp:precise /O2 /W4 /WX /DNOMINMAX"
%HOST% /I"%B%" "%S%fp64_dense_test.cpp" /Fo"%B%\test.obj" /Fe"%B%\test.exe" || exit /b 1
"%B%\test.exe" "%B%\synthetic" || exit /b 1
%HOST% /I"%B%" /c "%S%fp64_dense_main.cpp" /Fo"%B%\main.obj" || exit /b 1
"%CUDA_PATH%\bin\nvcc.exe" -std=c++20 --expt-relaxed-constexpr --use-local-env -Xcompiler="/utf-8 /MD /EHsc /O2" -DNOMINMAX -I"%B%" -gencode arch=compute_86,code=sm_86 -gencode arch=compute_120,code=sm_120 -c "%S%fp64_dense.cu" -o "%B%\device.obj" || exit /b 1
link /nologo /out:"%B%\fp64_dense.exe" "%B%\main.obj" "%B%\device.obj" /libpath:"%CUDA_PATH%\lib\x64" cudart.lib cudadevrt.lib || exit /b 1
exit /b 0
