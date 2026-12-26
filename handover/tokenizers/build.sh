cd /home/user/modelkaizo/.claude/worktrees/agent-a728deb572dee6164; T=/tmp/claude-0/s/353313142956/scratchpad/tokenizers
g++ -O3 -std=c++20 -Wall -Wextra -Wno-missing-field-initializers -Iengine/src $T/src/tk.cpp engine/src/tokenizer.cpp engine/src/unicode.cpp -o $T/tk 2>&1 | grep -v Wmissing-field | head -30
[ "$1" = old ] && g++ -O3 -std=c++20 -I$T/old $T/src/tk.cpp $T/old/tokenizer.cpp -o $T/tk_old
ls -la $T/tk $T/tk_old
