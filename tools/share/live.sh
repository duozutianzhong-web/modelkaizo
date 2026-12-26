#!/bin/bash
# Builds what is checked out, starts it in place of the version that is running, and keeps it reachable through worker.js.
# live.sh MODEL [options of `modelkaizo serve`]. Run deploy.sh first.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); keys=${SHARE_KEYS:-$HOME/.modelkaizo-share}; live=$keys/live; port=${PORT:-8090}
umask 077; mkdir -p "$live"; url=$(cat "$keys/url")
cmake -S "$here/../../engine" -B "$live/build" -DCMAKE_BUILD_TYPE=Release > /dev/null; cmake --build "$live/build" -j"$(nproc)" --target modelkaizo > "$live/build.log" 2>&1 || { tail -20 "$live/build.log"; exit 1; }
nobody="X-Secret: $(od -An -N32 -tx1 /dev/urandom | tr -d ' \n')"
busy() { curl -s -m 5 -H "$nobody" "http://127.0.0.1:$port/api/status" | grep -q '"busy":true'; }
for _ in $(seq 120); do busy || break; sleep 5; done  # let a reply finish
# After a restart of the PC the number in the file can belong to another program.
stop() { local p; p=$(cat "$live/$1.pid" 2>/dev/null) && grep -qzx keep "/proc/$p/cmdline" 2>/dev/null && kill "$p" || true; rm -f "$live/$1.pid"; }
stop server; stop agent; sleep 1; cp "$live/build/modelkaizo" "$live/modelkaizo"
# Each runs in a loop, so that it comes back by itself; stopping the loop stops the program. Of what it says the last megabyte is kept, or two.
keep() { log=$live/$name.log setsid bash -c 'trap "kill \$p \$q 2>/dev/null; exit" TERM
  while :; do if [ "$(stat -c %s "$log")" -gt 2000000 ]; then tail -c 1000000 "$log" > "$log.tmp"; cat "$log.tmp" > "$log"; rm "$log.tmp"; fi; sleep ${LOOK:-3600}; done & q=$!
  while :; do "$@" & p=$!; wait $p; sleep 2; done' keep "$@" < /dev/null >> "$live/$name.log" 2>&1 & echo $! > "$live/$name.pid"; }
name=server; keep "$live/modelkaizo" serve "$1" --port "$port" --dir "$live/chats" "${@:2}" --shared
for _ in $(seq 120); do curl -s -m 2 -H "$nobody" "http://127.0.0.1:$port/api/status" > /dev/null && break; sleep 1; done
export SHARE_URL=$url SHARE_AGENT_KEY=$(cat "$keys/agent") PORT=$port NODE_USE_ENV_PROXY=1; name=agent; keep node "$here/agent.mjs"
curl -s -m 5 -H "$nobody" "http://127.0.0.1:$port/api/status"; echo
# The link carries the engine's public key, by which browsers know it through the relay; the relay never gets to see that part.
[ ! -s "$keys/access" ] || echo "$url/#key=$(cat "$keys/access")&$("$live/modelkaizo" link)" > "$keys/link"
echo "The link for browsers: $url/#key=(what opens the page)&$("$live/modelkaizo" link)$([ ! -s "$keys/access" ] || echo ", whole in $keys/link")"
