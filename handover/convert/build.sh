#!/bin/bash
S=/tmp/claude-0/s/353313142956/scratchpad; cd /home/user/modelkaizo/.claude/worktrees/agent-a30bd68c0b3a8dc11
[ -f $S/convert/build/CMakeCache.txt ] || cmake -S engine -B $S/convert/build -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build $S/convert/build --target modelkaizo test_pack 2>&1 | grep -E "error|warning: unused|Error|Built"
g++ -O2 -std=c++20 -Iengine/src $S/convert/same.cpp $S/convert/build/libmk.a -o $S/convert/same -pthread
time $S/convert/build/test_pack
