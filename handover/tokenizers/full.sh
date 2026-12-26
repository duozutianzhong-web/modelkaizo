# takes families from $T/todo until the time is up
T=/tmp/claude-0/s/353313142956/scratchpad/tokenizers; PY="$T/../ref/venv/bin/python -I"; export SHRINK=${SHRINK:-60} SHOW=${SHOW:-12}
while [ $SECONDS -lt ${MOST:-95} ]; do
  f=$(flock $T/todo.lock sh -c "head -1 $T/todo; sed -i 1d $T/todo"); [ -z "$f" ] && break
  $PY $T/src/fuzz.py 1000000 $((160 - SECONDS)) $f > $T/full/$f.log 2>&1; tail -n +1 $T/full/$f.log | head -1 >> $T/full.log
done
