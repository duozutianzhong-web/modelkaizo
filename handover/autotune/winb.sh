#!/bin/bash
S=/tmp/claude-0/s/353313142956/scratchpad; W=/home/user/modelkaizo/.claude/worktrees/agent-a3b33d08332724540/engine; cd $S/autotune
cmake -S $W -B bw -DCMAKE_TOOLCHAIN_FILE=$S/windows/mingw.cmake -DCMAKE_EXE_LINKER_FLAGS=-s >/dev/null || exit 1
cmake --build bw -j2 --target ${1:-modelkaizo} 2>&1 | grep -E "error|warning|Built|\*\*\*" -A3
