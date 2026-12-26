#!/bin/bash
# In a control group of its own: a limit on processor time, then one on RAM with another program that takes some of it for a while.
S=/tmp/claude-0/s/353313142956/scratchpad; cd $S/autotune; C=/sys/fs/cgroup/cpu/autotune M=/sys/fs/cgroup/memory/autotune; m=$S/small/granite-3.1-1b-a400m-instruct-Q4_K_M.mkp; I=ids_granite-3.1-1b-a400m-instruct-Q4_K_M.txt
trap 'rmdir $C $M' EXIT; mkdir -p $C $M
for q in 200000 100000; do echo $q > $C/cpu.cfs_quota_us; for b in "old|$S/bins/w4" "new|./mk1a" "old|$S/bins/w4" "new|./mk1a"; do (echo $BASHPID > $C/cgroup.procs; exec python3 cpu.py "quota $q ${b%%|*}" ${b#*|} eval $m --ids $I --gen 60 --ram 2 --ctx 2048 --temp 0); done; done
echo 2000000000 > $M/memory.limit_in_bytes
(echo $BASHPID > $M/cgroup.procs; exec python3 cpu.py "limit 2GB" ./mk1a eval $m --ids $I --gen 60 --ctx 2048 --temp 0)
(echo $BASHPID > $M/cgroup.procs; (sleep 2.5; exec python3 -c 'import time; b=bytearray(700<<20); time.sleep(4)') & python3 cpu.py "and a neighbour" ./mk1a eval $m --ids $I --gen 400 --ctx 2048 --temp 0; wait; grep -E "^(max|total_swap|rss )" $M/memory.stat; cat $M/memory.max_usage_in_bytes $M/memory.failcnt)
