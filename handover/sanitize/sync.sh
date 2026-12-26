#!/bin/bash
# Copies the worktree's sources and gives every allocation its exact size, so that overruns are seen.
S=/tmp/claude-0/s/353313142956/scratchpad/sanitize; W=/home/user/modelkaizo/.claude/worktrees/agent-ab02d56cf9422cb49
mkdir -p $S/tree; rsync -rc --delete $W/engine $W/web $S/tree/ 2>/dev/null || { rm -rf $S/tree; mkdir -p $S/tree; cp -a $W/engine $W/web $S/tree/; }
python3 - $S/tree/engine <<'P'
import sys,re
d=sys.argv[1]; p=d+'/src/platform.cpp'; s=open(p).read()
s=s.replace("static constexpr size_t kHuge = size_t(2) << 20;","static constexpr size_t kHuge = size_t(1) << 60;").replace("posix_memalign(&p, kPage, align_up(n, kPage))","posix_memalign(&p, kPage, n)")
open(p,'w').write(s); p=d+'/CMakeLists.txt'; s=open(p).read(); s=s.replace("-O3 ","-O1 -g1 "); open(p,'w').write(s)
P
