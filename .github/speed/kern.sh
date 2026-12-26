#!/usr/bin/env bash
set -e; export PYTHONUTF8=1 MSYS2_ARG_CONV_EXCL='*'
programs=
build() {  # NAME COMPILER [PATCH...]: kern of the sources with these changes
  local name=$1 cxx=$2; shift 2; cp -r engine engine-$name; for p in "$@"; do sed 's/\r$//' .github/speed/$p > p.txt; find engine-$name/src -name '*.inl' -o -name '*.h' | xargs sed -i 's/\r$//'; patch -p2 -d engine-$name < p.txt; done
  if cmake -G Ninja -S engine-$name -B b-$name -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=$cxx > $name.txt && cmake --build b-$name --target kern >> $name.txt 2>&1; then programs="$programs $name=b-$name/kern"; grep -i 'warning' $name.txt | sort -u | head -5 || true; else echo "$name does not build"; tail -40 $name.txt; fi
}
if [ "$RUNNER_OS" = Windows ]; then
  powershell -c '(Get-CimInstance Win32_Processor | Select-Object Name | Format-List | Out-String).Trim()'
  build cl cl; build attr cl attr.patch; build flat cl flat.patch
  CXXFLAGS="-DWIN32 -EHsc -Ob3" build ob3 cl
  CXXFLAGS="-DWIN32 -EHsc -D_ALLOW_COMPILER_AND_STL_VERSION_MISMATCH" build clang clang-cl
else lscpu | grep 'Model name'; build gcc g++; build clang clang++; fi
python .github/speed/kern.py 5 $programs
