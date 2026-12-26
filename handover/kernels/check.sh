# new kernels against the old library: the unit test and a hash of random products (old and new must print the same hashes)
S=/tmp/claude-0/s/353313142956/scratchpad/kernels; W=/home/user/modelkaizo/.claude/worktrees/agent-a04af48c03efb2def; cd $S
F="-std=c++20 -O3 -Wall -Wextra -I$W/engine/src"
g++ $F -mavx2 -mfma -mf16c -mavx512f -mavx512bw -mavx512dq -mavx512vl -mavx512vbmi -mavx512vnni -mgfni -mprefer-vector-width=512 -c $W/engine/src/kernels_avx512.cpp -o k512.o && g++ $F -c $W/engine/src/kernels.cpp -o kern.o || exit 1
g++ $F $W/engine/tests/test_kernels.cpp kern.o k512.o build/libmk.a -lpthread -o test_new && ./test_new | grep -v "^ok"
g++ $F -c kb.cpp -o kb.o && g++ kb.o build/libmk.a -lpthread -o kb_old && g++ kb.o kern.o k512.o build/libmk.a -lpthread -o kb_new
for v in old new old new; do echo $v; ./kb_$v 1 1 5 D3 Y3 X3; done
