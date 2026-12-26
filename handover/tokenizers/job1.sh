T=/tmp/claude-0/s/353313142956/scratchpad/tokenizers; W=/home/user/modelkaizo/.claude/worktrees/agent-a728deb572dee6164; PY="$T/../ref/venv/bin/python -I"
[ $T/tk -nt $W/engine/src/tokenizer.cpp ] || bash $T/src/build.sh
g++ -O1 -std=c++20 -Wall -Wextra -I$W/engine/src $W/engine/tests/test_tokenizer.cpp $W/engine/src/tokenizer.cpp $W/engine/src/unicode.cpp -o $T/test_tokenizer 2>&1 | head -20; $T/test_tokenizer > $T/test.log 2>&1; echo test $?
export SHRINK=25 SHOW=7; $PY $T/src/fuzz.py 20000 12 qwen4 qwen3 qwen36 llama3 glm53 nemo dsv3 dsv2 dscoder phi4mini granite31 granite4 smollm2 olmoe > $T/f1.log 2>&1
