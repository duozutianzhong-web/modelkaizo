#!/bin/bash
# contend.sh MODEL GEN BIN LOADS PRIORITIES THREADS: next to L busy threads of another program (0.5: one that is busy half of the time); the last number: how much of its speed alone the other program keeps
S=/tmp/claude-0/s/353313142956/scratchpad; m=$1 g=$2 B=${3:-$S/bins/w4} loads=${4:-0.5 1 2 4} prio=${5:-0} threads=${6:-4 3 2}; cd $S/autotune; alone=$(./load2 1 0.4)
for L in $loads; do for n in $prio; do for t in $threads; do c=$(awk -v l=$L 'BEGIN{c=int(l);print c<l?c+1:c}'); $PRE ./load2 $c 60 0 $(awk -v l=$L -v c=$c 'BEGIN{print l/c}') > l.$$ & p=$!
 r=$(nice -n $n python3 cpu.py "load $L nice $n" $B eval $S/small/$m.mkp --ids ids_$m.txt --gen $g --ram 2 --ctx 2048 --temp 0 $([ $t = x ] || echo --threads $t)); kill $p; wait $p; echo "$r | $(awk -v a=$alone '{printf "%.0f%%", 100*$1/a}' l.$$)"; done; done; done; rm l.$$
