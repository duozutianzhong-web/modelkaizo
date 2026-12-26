#!/bin/bash
# does the next open steps of the experiment, one job at a time, at most 165 s: recordings, preparation, training runs
S=@S@; E=/home/user/modelkaizo/engine; P=$S/ref/venv/bin/python; cd $S/drafter; date +%T; exec 6>rec/.lock; flock -n 6 || { echo busy; exit 1; }
[ rec/rec -nt src/rec.cpp -a rec/rec -nt src/transformer_rec.cpp ] || g++ -std=c++20 -O2 -mavx2 -mfma -mf16c -I$E/src src/rec.cpp src/transformer_rec.cpp $E/build/libmk.a -lpthread -Wl,--allow-multiple-definition -o rec/rec || exit 1
rm -f rec/*.raw
for x in test:0 test:16 train:0 train:16 train:32 train:48 train:64 train:80 train:96 train:112 train:128; do set=${x%:*}; a=${x#*:}; n=${set/train/tr}$a; [ -f rec/$n.npz ] && continue
[ $SECONDS -gt 85 ] && exit
timeout $((160-SECONDS)) rec/rec $S/small/Qwen3-0.6B-Q8_0.mkp rec/$set.ids rec/$n.raw 256 16 $a $((a+16)) $((2+a)) $((130-SECONDS)); $P -I src/conv.py $n $set; rm -f rec/$n.raw; date +%T; done
while read -r name need cmd; do
  [ -z "$name" -o -f src/done/$name ] && continue; [ $((SECONDS+need)) -gt 166 ] && continue
  touch src/done/$name; echo "== $name: $cmd"; (cd src; timeout $((167-SECONDS)) $P $cmd) > src/done/$name 2>&1; echo "exit $? $(date +%T)" >> src/done/$name; tail -n 12 src/done/$name
done < src/steps.txt
