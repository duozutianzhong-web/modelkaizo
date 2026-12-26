# fz1.sh SECONDS SEED : the parsers of text
cd /tmp/claude-0/s/353313142956/scratchpad/sanitize; export UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 ASAN_OPTIONS=max_allocation_size_mb=2000:detect_leaks=0 MOST=20000
one() { ./fuzz $1 $T $R "${@:2}" > fo-$1.txt 2>&1; echo "$1 exit $?"; tail -n 1 fo-$1.txt; }
T=$1; R=$2
(one json seeds/json1 seeds/chat1 seeds/send1 seeds/web1; one web seeds/web1 seeds/web2; one http seeds/http1 seeds/http2) &
(one condense seeds/cond1; one tok seeds/tok1 seeds/cond1; one format ../formats/t/*.jinja) & wait
