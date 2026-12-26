cd /tmp/claude-0/s/353313142956/scratchpad/convert; W=/home/user/modelkaizo/.claude/worktrees/agent-a30bd68c0b3a8dc11/engine/src
for f in qmat gguf platform; do [ -f old_$f.o ] || g++ -O3 -std=c++20 -Dmk=mkold -c oldsrc/$f.cpp -o old_$f.o || exit 1; done
g++ -O3 -std=c++20 -I$W pg.cpp $W/qmat.cpp $W/gguf.cpp $W/platform.cpp old_*.o -o pg -pthread && ./pg
