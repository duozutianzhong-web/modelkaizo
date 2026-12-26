#!/bin/bash
# adapt.sh "LOADS" : the default of the old and the new binary, and --quiet, next to a load of L processors ("i4": 4 of the idle class); the last number: how much of its speed alone the other program keeps
S=/tmp/claude-0/s/353313142956/scratchpad; m=granite-3.1-1b-a400m-instruct-Q4_K_M; cd $S/autotune; alone=$(./load2 1 0.4)
for L in $1; do for c in "old|$S/bins/w4|" "new|./mk1a|" "quiet|./mk1a|--quiet"; do IFS='|' read -r l b o <<< "$c"; pre=; n=$L; [ ${L:0:1} = i ] && { pre="chrt -i 0"; n=${L:1}; }; : > a.$$; p=
 [ $n = 0 ] || { k=$(awk -v l=$n 'BEGIN{c=int(l);print c<l?c+1:c}'); $pre ./load2 $k 60 0 $(awk -v l=$n -v c=$k 'BEGIN{print l/c}') > a.$$ & p=$!; }
 r=$(python3 cpu.py "load $L $l" $b eval $S/small/$m.mkp --ids ids_$m.txt --gen ${G:-100} --ram 2 --ctx 2048 --temp 0 $o); [ -z "$p" ] || { kill $p; wait $p; }; echo "$r | $(awk -v a=$alone '{printf "%.0f%%", 100*$1/a}' a.$$)"; done; done; rm a.$$
