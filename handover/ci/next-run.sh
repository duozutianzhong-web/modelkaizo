cd /home/user/modelkaizo/.claude/worktrees/agent-a94aa2b421f16b15f; PY=/tmp/claude-0/s/353313142956/scratchpad/ref/venv/bin/python; P=/tmp/claude-0/s/353313142956/scratchpad/ci/b/modelkaizo; export PYTHONDONTWRITEBYTECODE=1 JOBS=2; M=/tmp/claude-0/s/353313142956/scratchpad/ci/m
time (cmake -S engine -B /tmp/claude-0/s/353313142956/scratchpad/ci/b >/dev/null && cmake --build /tmp/claude-0/s/353313142956/scratchpad/ci/b -j2 2>&1 | tail -3)
echo "== run"; time timeout 40 $PY engine/tests/tiny/run.py $P 13/13
for i in avx512 avxvnni avx2 scalar; do $P pack $M/qf.mkp $M/qf.gguf >/dev/null; MK_ISA=$i $P eval $M/qf.mkp --ids $M/ids.txt --gen 21 --ram 1 --ctx 1024 --threads 1 --draft 0 --echo 0 --logits $M/lg.$i 2>&1 | grep -a gen: ; done
echo "== server"; time timeout 50 $PY engine/tests/server.py $P
echo "== search"; time timeout 40 $PY engine/tests/search.py $P
$PY /tmp/claude-0/s/353313142956/scratchpad/ci/ref4.py $M/qf.gguf engine/tests/tiny/expected.json $M/r32.npy | tail -1; $PY /tmp/claude-0/s/353313142956/scratchpad/ci/ref4.py $M/qf.gguf engine/tests/tiny/expected.json $M/r64.npy 64 | tail -1
$PY /tmp/claude-0/s/353313142956/scratchpad/ci/cmp.py $M
