cd /tmp/claude-0/s/353313142956/scratchpad/glm/dry; L=/home/user/modelkaizo/.claude/worktrees/agent-a012fe5e515e19db5/build/libmk.a
for f in pack weight_store main; do ccache g++ -std=c++20 -O2 -I/home/user/modelkaizo/.claude/worktrees/agent-a012fe5e515e19db5/engine/src -c $f.cpp -o $f.o || exit 1; done
g++ main.o pack.o weight_store.o $L -lpthread -o dry && ls -la dry
