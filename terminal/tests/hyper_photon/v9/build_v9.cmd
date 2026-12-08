@echo off
setlocal
nvcc -O3 -std=c++17 -arch=sm_120 hyper_photon_v9_ultimate_cuda.cu -o v9_sm120.exe
if errorlevel 1 exit /b 1
nvcc -O3 -std=c++17 -arch=sm_86  hyper_photon_v9_ultimate_cuda.cu -o v9_sm86.exe
if errorlevel 1 exit /b 1
echo Build OK: v9_sm120.exe and v9_sm86.exe
