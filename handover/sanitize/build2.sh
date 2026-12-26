#!/bin/bash
# build2.sh asan|tsan TARGETS... : in turns of at most 170 s
S=/tmp/claude-0/s/353313142956/scratchpad; k=$1; shift; case $k in asan) F="-fsanitize=address,undefined,float-cast-overflow -fno-sanitize=vptr -fno-omit-frame-pointer";; tsan) F="-fsanitize=thread -fno-omit-frame-pointer";; esac
cd $S/sanitize
cat > step-$k.sh <<X
[ -f $k/build.ninja ] || cmake -G Ninja -S tree/engine -B $k -DCMAKE_BUILD_TYPE=None -DCMAKE_CXX_FLAGS="$F" -DCMAKE_EXE_LINKER_FLAGS="$F" >/dev/null || exit 1
exec ninja -C $k -j2 $*
X
for t in $(seq 40); do date +%T; $S/lock.sh shared bash step-$k.sh > out-$k.txt 2>&1; r=$?; tail -1 out-$k.txt | cut -c1-150; [ $r = 124 ] && continue; grep -A20 "error:\|FAILED" out-$k.txt | head -40; exit $r; done
