#!/bin/bash
# cmp.sh ROUNDS IDS GEN "label|binary|options"...: alternately, on the big model at 5GB
S=/tmp/claude-0/s/353313142956/scratchpad; r=$1 I=$2 G=$3; shift 3
for i in $(seq $r); do for c in "$@"; do IFS='|' read -r l b o <<< "$c"; python3 $S/autotune/cpu.py "$l" $b eval /home/user/models/qwen4/model.mkp --ids $I --gen $G --temp 0 $o; done; done
