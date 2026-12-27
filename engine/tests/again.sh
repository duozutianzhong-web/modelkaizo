#!/usr/bin/env bash
# Something that needs the network and has nothing to do with the program: again.sh COMMAND... tries it up to three times.
for i in 1 2 3; do "$@" && exit; echo "attempt $i of 3 failed: $*"; sleep $((i * 10)); done; exit 1
