#!/bin/bash
cd /tmp/claude-0/s/353313142956/scratchpad/autotune
for T in 4 3; do ./hurt $T nobody; done
for l in "1 0.1" "1 0.3" "1 1" "2 1"; do set -- $l; ./load2 $1 20 0 $2 >/dev/null & p=$!; for T in 4 3; do ./hurt $T "$1x$2"; done; kill $p; wait $p; done
chrt -i 0 ./load2 4 20 > /dev/null & p=$!; for T in 4 3; do ./hurt $T "idle-class 4"; done; kill $p; wait $p
nice -n 15 ./load2 4 20 > /dev/null & p=$!; for T in 4 3; do ./hurt $T "nice15 4"; done; kill $p; wait $p
