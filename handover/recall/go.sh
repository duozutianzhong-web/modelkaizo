#!/bin/bash
# go.sh NAME LENGTHS SPLIT [v KINDS]: compiles src/NAME (a snapshot of recall.cpp, recall.h, bench.cpp) and measures it
cd /tmp/claude-0/s/353313142956/scratchpad/recall; W=/home/user/modelkaizo/.claude/worktrees/agent-af04fbbe3bd47c762/engine/src; n=$1; shift; L="$1"; shift
for f in tokenizer pack platform threadpool; do [ obj/$f.o -nt $W/$f.cpp ] || g++ -std=c++20 -O2 -I $W -c $W/$f.cpp -o obj/$f.o & done; wait
D=-DNEW; [ $n = old ] && D=
[ bin/$n -nt src/$n/recall.cpp -a bin/$n -nt src/$n/bench.cpp ] || g++ -std=c++20 -O3 -Wall -Wextra $D -I src/$n -I $W src/$n/bench.cpp src/$n/recall.cpp obj/*.o -Wl,--unresolved-symbols=ignore-all -lpthread -o bin/$n || exit 1
[ -n "$SETS" ] || export DUMP=out/dump_${n}_; for l in $L; do ./bin/$n /home/user/models/qwen4/model.mkp $l "$@"; done
