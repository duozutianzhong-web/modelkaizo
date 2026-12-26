S=/tmp/claude-0/s/353313142956/scratchpad; cd $S/convert; G=/home/user/models/small/qwen2.5-0.5b-instruct-q4_k_m.gguf; t() { local a=$(date +%s.%N); "$@" > last.txt 2>&1 || cat last.txt; echo "$(date +%s.%N) $a" | awk '{printf "%.2f ", $1-$2}'; }
echo "qwen2.5 0.5B, 491 MB, into RAM: old new"; for i in 1 2 3; do t $S/bins/k18 pack /dev/shm/convert-o.mkp $G; [ $i = 3 ] || rm /dev/shm/convert-o.mkp; t build/modelkaizo pack /dev/shm/convert-n.mkp $G; [ $i = 3 ] || rm /dev/shm/convert-n.mkp; echo; done; tail -5 last.txt
[ -x same ] && ./same /dev/shm/convert-o.mkp /dev/shm/convert-n.mkp; rm -f /dev/shm/convert-?.mkp
echo "random experts, 81 MB, to the SSD: old new"; for i in 1 2 3 4 5; do t $S/bins/k18 pack o.mkp /dev/shm/convert-mid.gguf; t build/modelkaizo pack n.mkp /dev/shm/convert-mid.gguf; echo; done
[ -x same ] && ./same o.mkp n.mkp; rm -f o.mkp n.mkp
