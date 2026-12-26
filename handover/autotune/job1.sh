#!/bin/bash
# build, the changed file with the Windows compiler, simulation of the trials
S=/tmp/claude-0/s/353313142956/scratchpad; W=/home/user/modelkaizo/.claude/worktrees/agent-a3b33d08332724540/engine; cd $S/autotune
date; (cd $W && cmake -S . -B build -DCMAKE_BUILD_TYPE=Release >/dev/null && cmake --build build -j2 --target modelkaizo 2>&1 | grep -E 'error|warning|Built' -A4) && cp $W/build/modelkaizo mk1
x86_64-w64-mingw32-g++-posix -std=c++20 -O1 -Wall -Wextra -c $W/src/machine.cpp -I$W/src -o win_machine.o 2>&1 | grep -E 'error|warning' -A3; ls win_machine.o
g++ -std=c++20 -O1 -Wall -Wextra -I$W/src sim.cpp -o sim 2>&1 | grep -E 'error|warning' -A3; ./sim; date
