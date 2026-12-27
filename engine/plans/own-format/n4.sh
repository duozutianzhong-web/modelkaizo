#!/bin/bash
# today / four = qkv_gate, ssm_out, head, attn_q in N4 / all4 = all fixed layers in N4: same 300 words one a pass, and own text (100 words, temperature 0), 5 GB, AVX2 and AVX-512, alternating
P=/home/user/packs; W=/home/user/work; E=/home/user/wt-budget/build/modelkaizo; T=$P/tmp/n4; rm -rf $T; mkdir -p $T
tr -s ' \n' '\n' < $W/long.ids | head -300 | tr '\n' ' ' > $T/ja.f; tr -s ' \n' '\n' < $W/longcode.ids | head -300 | tr '\n' ' ' > $T/py.f; exec 9>$W/lock
for r in 1 2; do o="today four all4"; ((r%2)) || o="all4 four today"; for k in $o; do $P/set.sh $k > $T/set.$k 2>&1 9>&- || { echo "set $k failed"; tail -2 $T/set.$k; continue; }
  flock 9; echo "$r $k disk $(dd if=$P/work.mkp of=/dev/null bs=4M count=384 skip=$((900*r)) iflag=direct 2>&1 | tail -1 | grep -oE '[0-9.]+ [MG]B/s') $(date +%H:%M:%S)" >> $T/disk
  for i in avx2 avx512; do export MK_ISA=$i; for t in ja py; do timeout 120 $E eval $P/work.mkp --ids $W/co/$t.ids --gen 100 --temp 0 --ram 5 > $T/$k.$i.$t.gen.$r 2>&1; timeout 120 $E eval $P/work.mkp --ids $T/$t.f --chunk 1 --ram 5 > $T/$k.$i.$t.fix.$r 2>&1; done; done; flock -u 9; done; done
$P/set.sh today | tail -1 | cut -c1-120
