#!/usr/bin/env bash
set -e; export PYTHONUTF8=1 MSYS2_ARG_CONV_EXCL='*'
programs=
build() {  # NAME COMPILER [PATCH...]: kern of the sources with these changes
  local name=$1 cxx=$2; shift 2; cp -r engine engine-$name; for p in "$@"; do sed 's/\r$//' .github/speed/$p > p.txt; find engine-$name/src -name '*.inl' -o -name '*.h' | xargs sed -i 's/\r$//'; patch -p2 -d engine-$name < p.txt; done
  if cmake -G Ninja -S engine-$name -B b-$name -DCMAKE_BUILD_TYPE=Release "-DCMAKE_CXX_COMPILER=$cxx" > $name.txt && cmake --build b-$name --target kern modelkaizo test_kernels >> $name.txt 2>&1; then programs="$programs $name=b-$name/kern"; b-$name/test_kernels | grep -E 'same bits|FAIL|passed' | sed "s/^/KERNELS $name /"; grep -i 'warning' $name.txt | sort -u | head -5 || true; else echo "$name does not build"; tail -40 $name.txt; fi
}
if [ "$RUNNER_OS" = Windows ]; then
  powershell -c '(Get-CimInstance Win32_Processor | Select-Object Name | Format-List | Out-String).Trim()'
  vs=$(cygpath -m "$VSINSTALLDIR")/VC/Tools/Llvm/x64/bin/clang-cl.exe; for c in clang-cl "$vs"; do echo "COMPILER $c"; "$c" --version | head -1 || true; done
  build cl cl; CXXFLAGS="-DWIN32 -EHsc" build clang "$vs"
else lscpu | grep 'Model name'; build gcc g++; build clang clang++; fi
python .github/speed/kern.py 3 $programs
python .github/speed/bits.py ${programs//kern/modelkaizo}
python .github/speed/make.py m.gguf
first=$(set -- $programs; echo ${1#*=}); ${first%kern}modelkaizo pack m.mkp m.gguf | tail -1; rm m.gguf
for isa in avx512 avxvnni avx2; do echo "SPEED for ${isa:-what the CPU can}"; MK_ISA=$isa; export MK_ISA; [ -n "$isa" ] || unset MK_ISA; python .github/speed/run.py m.mkp 6 ${programs//kern/modelkaizo} || true; done
