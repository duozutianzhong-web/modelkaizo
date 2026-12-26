cd /tmp/claude-0/s/353313142956/scratchpad/convert; R=/home/user/modelkaizo/.claude/worktrees/agent-a30bd68c0b3a8dc11/engine; W=$R/src
x86_64-w64-mingw32-g++-posix -O1 -std=c++20 -I$W $R/tests/test_pack.cpp stub.cpp $W/pack.cpp $W/gguf.cpp $W/qmat.cpp $W/platform.cpp $W/threadpool.cpp -o test_pack.exe -static -lpsapi -lws2_32 2>&1 | grep -E "error|undefined"
time timeout 120 env -i HOME=$PWD PATH=/usr/bin:/bin WINEPREFIX=$PWD/wine WINEDEBUG=-all LC_ALL=C.UTF-8 wine test_pack.exe
