#!/bin/bash
T=/tmp/claude-0/s/353313142956/scratchpad/tokenizers
while read n r; do [ -z "$n" ] || [ -f $T/dat/$n.mkp.xz ] || $T/src/get.sh $n $r; done < $1
