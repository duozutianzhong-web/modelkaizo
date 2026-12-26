cd /tmp/claude-0/s/353313142956/scratchpad/sanitize/asan; export UBSAN_OPTIONS=print_stacktrace=1
for t in test_web_search; do echo "== $t"; timeout 80 ./$t 2>&1 | grep -v "^ok " | tail -25; echo "exit ${PIPESTATUS[0]}"; done
