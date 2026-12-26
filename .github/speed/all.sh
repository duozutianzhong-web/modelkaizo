#!/usr/bin/env bash
set -e; export PYTHONUTF8=1 WSL_UTF8=1 MSYS2_ARG_CONV_EXCL='*'
build() { cmake -G Ninja -S engine -B $1 -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=$2 $3 > $1.txt && cmake --build $1 --target modelkaizo pool >> $1.txt 2>&1 || { tail -50 $1.txt; return 1; }; }
if [ "$RUNNER_OS" = Windows ]; then
  powershell -c '(Get-CimInstance Win32_Processor | Select-Object Name,NumberOfCores,NumberOfLogicalProcessors | Format-List | Out-String).Trim()'
  build cl cl; first=cl/modelkaizo.exe; programs="cl=$first"; cl/pool.exe
  export CXXFLAGS="-DWIN32 -EHsc -D_ALLOW_COMPILER_AND_STL_VERSION_MISMATCH"; if build clang clang-cl; then programs="$programs clang=clang/modelkaizo.exe"; fi
else lscpu | grep -E 'Model name|^CPU\(s\)|Thread'; first=linux/modelkaizo; linux/pool; programs="gcc=$first small=$first"; fi
python .github/speed/make.py m.gguf; $first pack m.mkp m.gguf | tail -1; rm m.gguf
if [ "$RUNNER_OS" = Windows ]; then
  if curl -fsSo base.tar.gz https://cdimage.ubuntu.com/ubuntu-base/releases/24.04/release/ubuntu-base-24.04.3-base-amd64.tar.gz && timeout 180 wsl --import lin 'D:\lin' base.tar.gz --version 2; then
    python -c "open('ids.txt','w',newline='').write(' '.join(str(3+i*i*7%250) for i in range(256)))"
    here=/mnt/d/a/modelkaizo/modelkaizo; timeout 180 wsl -d lin --exec sh -c "uname -r; cat /sys/kernel/mm/transparent_hugepage/enabled; nproc; cp $here/m.mkp $here/ids.txt / && cp $here/linux/modelkaizo $here/linux/pool / && chmod +x /modelkaizo /pool && /pool" && programs="$programs wsl=/modelkaizo"
  else echo 'WSL does not start'; fi
fi
python .github/speed/run.py m.mkp 12 $programs
