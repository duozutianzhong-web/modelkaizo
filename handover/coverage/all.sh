#!/bin/bash
# Configures, builds and runs the quick tests, in one turn at the lock.
S=/tmp/claude-0/s/353313142956/scratchpad; W=/home/user/modelkaizo/.claude/worktrees/agent-a97179dc3d380407f; B=$S/coverage/build; G=$S/lcpp/src/vendor/llama.cpp/build/bin
[ -f $B/CMakeCache.txt ] || cmake -S $W/engine -B $B -DCMAKE_BUILD_TYPE=Release > $S/coverage/cmake.log 2>&1
cmake --build $B --target ${T:-modelkaizo test_kernels} -- -j2 > $S/coverage/build.log 2>&1; r=$?; grep -E "error|warning" -A3 $S/coverage/build.log | head -60; echo "build exit $r"; [ $r = 0 ] || exit $r
[ -f $B/test_kernels ] && { $B/test_kernels > $S/coverage/kernels.log; echo "test_kernels exit $?"; grep FAIL $S/coverage/kernels.log | head -40; }
g++ -std=c++20 -O1 -I$W/engine/src $S/coverage/src/types.cpp $W/engine/src/gguf.cpp $W/engine/src/platform.cpp -L$G -lggml-base -Wl,-rpath,$G -lpthread -o $B/types && $B/types
