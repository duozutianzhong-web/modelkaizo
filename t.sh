cd /home/user/merge; cmake -S engine -B build >/dev/null; cmake --build build -j4 --target $(printf 'test_gpu%s ' "$@") 2>&1 | grep -E "error|warning|Error" ; cd build
for t in "$@"; do (timeout 100 ./test_gpu$t > t$t.txt 2>&1; echo "$t exit $?") & done; wait
