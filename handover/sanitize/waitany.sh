#!/bin/bash
# waitany.sh FILES... : until one of them ends with an exit line that was not shown yet
cd /tmp/claude-0/s/353313142956/scratchpad/sanitize; for i in $(seq 57); do for f in "$@"; do if grep -q "^exit" $f 2>/dev/null && [ ! -e .shown-$f ] ; then touch .shown-$f; echo "== $f"; tail -n 70 $f | cut -c1-400; date +%T; exit; fi; done; sleep 2; done; date +%T; echo nothing yet
