#!/bin/bash
# all targets, the unit tests, and the changed files with the Windows compiler
S=/tmp/claude-0/s/353313142956/scratchpad; W=/home/user/modelkaizo/.claude/worktrees/agent-a3b33d08332724540/engine; cd $S/autotune
for f in machine platform weight_store layers system_load; do x86_64-w64-mingw32-g++-posix -std=c++20 -O1 -Wall -Wextra -c $W/src/$f.cpp -I$W/src -o win_$f.o 2>&1 | grep -E 'error|warning' -A3; ls -la win_$f.o; done
cd $W && cmake --build build -j2 2>&1 | grep -E 'error|warning|Built' -A4; for t in test_kernels test_chat_format "test_async_read 3" test_web_search test_system_load; do build/$t > $S/autotune/t.out 2>&1; echo "$t: $? $(tail -1 $S/autotune/t.out)"; done
