#!/bin/bash
# run.sh ARCH...: same tiny model through llama.cpp and our engine
cd /tmp/claude-0/s/353313142956/scratchpad/tiny; E=/home/user/modelkaizo/engine/build/modelkaizo
[ -f ids.txt ] || python3 -c "import random; random.seed(3); print(*[random.randrange(300) for _ in range(150)])" > ids.txt
for a in "$@"; do
 /tmp/claude-0/s/353313142956/scratchpad/ref/venv/bin/python mk.py $a $a.gguf 2>&1 | tail -1; $E pack $a.mkp $a.gguf > $a.pack 2>&1 || { echo "$a: $(tail -1 $a.pack)"; continue; }
 ../refrun2 $a.gguf ids.txt 20 $a.r.bin 2 > $a.r.txt 2> $a.r.err || { echo "$a: llama.cpp: $(grep -m2 -iE 'error|missing|fail' $a.r.err | tail -1)"; continue; }
 $E eval $a.mkp --ids ids.txt --gen 21 --logits $a.o.bin --ram 1 --ctx ${CTX:-4096} > $a.o.txt 2>&1 || { echo "$a: $(tail -1 $a.o.txt)"; continue; }
 python3 - $a <<'P'
import numpy as np,sys
a=sys.argv[1]; x=np.fromfile(a+'.r.bin',np.float32).reshape(150,-1); y=np.fromfile(a+'.o.bin',np.float32).reshape(150,-1); d=np.abs(x-y)
g=lambda p:[l for l in open(p,errors='replace') if l.startswith('gen:')][0].split()[1:21]
print(f'{a}: logits up to {np.abs(x).max():.1f}, largest difference {d.max():.1e} (first at token {int((d.max(-1)>1e-2).argmax()) if (d>1e-2).any() else "-"}), greedy {"same" if g(a+".r.txt")==g(a+".o.txt") else "differs"}')
P
done
