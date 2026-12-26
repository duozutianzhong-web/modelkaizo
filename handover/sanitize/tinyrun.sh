# tinyrun.sh BUILD PART
cd /tmp/claude-0/s/353313142956/scratchpad/sanitize; export UBSAN_OPTIONS=print_stacktrace=1; timeout 165 ../ref/venv/bin/python tree/engine/tests/tiny/run.py $1/modelkaizo $2 2>&1 | cut -c1-3000 | tail -80; echo "exit ${PIPESTATUS[0]}"
