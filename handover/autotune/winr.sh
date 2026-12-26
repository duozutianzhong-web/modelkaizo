#!/bin/bash
# the Windows program under wine: tiny number of tokens, default / quiet / fixed
S=/tmp/claude-0/s/353313142956/scratchpad; cd $S/autotune; m=granite-3.1-1b-a400m-instruct-Q4_K_M
for o in "" --quiet "--threads 4"; do echo "== $o"; timeout 60 $S/windows/wine.sh bw/modelkaizo.exe eval $S/small/$m.mkp --ids ids_$m.txt --gen 60 --ctx 2048 --temp 0 $o 2>&1 | grep -v "^gen\|fixme" | head -12; done
timeout 60 $S/windows/wine.sh bw/test_system_load.exe 2>&1 | grep -v fixme | cut -c1-200 | tail -30
