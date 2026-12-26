T=/tmp/claude-0/s/353313142956/scratchpad/tokenizers; W=/home/user/modelkaizo/.claude/worktrees/agent-a728deb572dee6164
[ $T/tk -nt $W/engine/src/tokenizer.cpp ] || bash $T/src/build.sh
mkdir -p /dev/shm/mktok-t; $T/../ref/venv/bin/python -I $T/src/texts.py $T /dev/shm/mktok-t
cd /dev/shm/mktok-t; M=/home/user/models/qwen4/model.mkp
timeout 60 $T/tk time $M english japanese code mixed one-line random-unicode letters kanji all-* > $T/time_new.log 2>&1
rm -rf /dev/shm/mktok-t
$T/../ref/venv/bin/python -I -u $T/src/uni.py $T/py $T/../ucd/cat16.txt > $T/uni.log 2>&1
