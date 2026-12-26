T=/tmp/claude-0/s/353313142956/scratchpad/tokenizers; PY="$T/../ref/venv/bin/python -I"
[ $T/tk -nt /home/user/modelkaizo/.claude/worktrees/agent-a728deb572dee6164/engine/src/tokenizer.cpp ] || bash $T/src/build.sh
export SHRINK=25 SHOW=7; $PY $T/src/fuzz.py 20000 12 internlm2:spm phi3 ernie ernie:spm yi yi:spm mistral03:spm sarashina:spm llmjp seed falcon3 minicpm5 hunyuan ministral3 gemma3:spm > $T/f2.log 2>&1
