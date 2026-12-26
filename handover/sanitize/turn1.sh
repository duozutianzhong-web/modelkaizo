# runs waiting tasks (q/NAME, one command) as long as this turn has time left
cd /tmp/claude-0/s/353313142956/scratchpad/sanitize; b=$SECONDS
while [ $((SECONDS - b)) -lt 85 ]; do t=$(ls q | sort | head -1); [ -n "$t" ] || exit 0; mv q/$t done/$t; { date +%T; timeout $((166 - SECONDS + b)) bash done/$t; r=$?; echo "exit $r"; date +%T; } > out-$t.txt 2>&1; rm -f .shown-out-$t.txt; [ $r = 124 ] && [ "$(head -1 done/$t)" = "# again" ] && mv done/$t q/$t; done
