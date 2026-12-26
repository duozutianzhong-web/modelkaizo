# serve.sh BUILD MODEL SECONDS THREADS
cd /tmp/claude-0/s/353313142956/scratchpad/sanitize; export UBSAN_OPTIONS=print_stacktrace=1 TSAN_OPTIONS="history_size=4 second_deadlock_stack=1"; rm -rf srv; mkdir srv
(ulimit -n 200; exec ./$1/modelkaizo serve tiny/$2.mkp --ram 1 --ctx 512 --port 8245 --dir srv/chats --threads 3 --search http://127.0.0.1:9/ > srv/log 2>&1) & p=$!
for i in $(seq 100); do curl -s -m 5 localhost:8245/api/status > /dev/null && break; sleep 0.3; done
timeout $(($3 + 60)) python3 stress.py 8245 $3 $4
kill -0 $p && echo "still running"; curl -s -m 20 localhost:8245/api/status; echo; kill $p; wait $p; echo "server exit $?"
grep -v "^error: \|^srv/chats" srv/log | head -60; grep "^error: \|^srv/chats" srv/log | sort | uniq -c | sort -rn | head -20
