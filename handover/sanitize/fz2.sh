# fz2.sh SECONDS SEED : models and saved states
cd /tmp/claude-0/s/353313142956/scratchpad/sanitize; [ fuzz.cpp -nt fuzz ] && bash step-fuzz.sh
export UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 ASAN_OPTIONS=max_allocation_size_mb=3000:detect_leaks=0
one() { case $1 in state) export MODEL=tiny/${2%-*}.mkp; [ $2 = glm5 ] && MODEL=tiny/glm5-next.mkp; [ $2 = qwen4 ] && MODEL=tiny/qwen4-mixed.mkp;; chat|send) export MODEL=tiny/$2.mkp;; esac; t=$1; m=$2; f=$3; TAG=-$m FOCUS=${4//:/,} ./fuzz $t $T $R $f > fo-$t-$m.txt 2>&1; echo "$t $m exit $?"; tail -n 1 fo-$t-$m.txt; }
T=$1; R=$2; shift 2
for a in "$@"; do echo $a; done | xargs -P2 -I{} bash -c "$(declare -f one); T=$T; R=$R; one \$(echo {} | tr , ' ')"
