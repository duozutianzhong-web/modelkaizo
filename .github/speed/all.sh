#!/usr/bin/env bash
set -e; export PYTHONUTF8=1
build() { cmake -G Ninja -S engine -B $1 -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=$2 > /dev/null && cmake --build $1 --target modelkaizo test_kernels > $1.txt 2>&1 || { tail -50 $1.txt; return 1; }; }
if [ "$RUNNER_OS" = Windows ]; then
  powershell -c '(Get-CimInstance Win32_Processor | Select-Object Name,NumberOfCores,NumberOfLogicalProcessors | Format-List | Out-String).Trim()'; powershell -c '(powercfg /getactivescheme)'
  cl 2>&1 | head -1; clang-cl --version | head -1; build cl cl; programs="cl=cl/modelkaizo.exe"
  export CXXFLAGS="-DWIN32 -EHsc -D_ALLOW_COMPILER_AND_STL_VERSION_MISMATCH"; if build clang clang-cl; then programs="$programs clang=clang/modelkaizo.exe"; fi
else lscpu | grep -E 'Model name|^CPU\(s\)|Thread|Hyperv'; cat /sys/kernel/mm/transparent_hugepage/enabled; build gcc g++; programs="gcc=gcc/modelkaizo"; if build clang clang++; then programs="$programs clang=clang/modelkaizo"; fi; fi
python .github/speed/make.py m.gguf; first=${programs%% *}; first=${first#*=}; $first pack m.mkp m.gguf | tail -1; rm m.gguf
python .github/speed/run.py m.mkp 5 $programs
$first bench m.mkp --ram 3 --threads 4
