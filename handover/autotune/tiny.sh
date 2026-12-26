#!/bin/bash
S=/tmp/claude-0/s/353313142956/scratchpad; W=/home/user/modelkaizo/.claude/worktrees/agent-a3b33d08332724540/engine; T=$S/autotune/tinytests; mkdir -p $T; cp $W/tests/tiny/* $T; sed -i 's/18473/8205/' $T/run.py
$S/ref/venv/bin/python $T/run.py $W/build/modelkaizo $1; echo "part $1: exit $?"
