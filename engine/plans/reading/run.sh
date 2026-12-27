cd ask; E=wt-wait/build/modelkaizo
for r in ${R:-1 2}; do for isa in avx512 avx2; do for c in ${C:-256 512 1024 2048 4096 8192}; do o=$isa.$c.$r; [ $r = 2 ] && [ $c = 256 ] && continue
 MK_REC=$PWD/$isa.$c.need MK_ISA=$isa timeout 300 $E eval models/model.mkp --ids ask.ids --chunk $c --batch $(( c>2048?c:2048 )) --ram 5 > $o.out 2>$o.err || echo "$o failed $(tail -1 $o.err)"
 python3 - $o $isa.$c.need <<'X'
import re,sys
s=open(sys.argv[1]+'.out').read(); f=lambda p:float((re.search(p,s) or [0,'nan'])[1]); n=[set(map(int,l.split()[1:])) for l in open(sys.argv[2])]; N=int(f(r'prompt: (\d+)')); d=set(); a=0
for i,l in enumerate(open(sys.argv[2])):
    q=l.split(); d|={(q[0],x) for x in q[1:]}; a+=len(q)-1
k=f(r'prompt: \d+ tokens, [\d.]+ tok/s \(([\d.]+)'); w=f(r'waiting for SSD ([\d.]+)'); mb=f(r'([\d.]+) MB read'); print(f"{sys.argv[1]:16} {N*k/1000:6.1f} s | per 1000: {k:6.1f} s, wait {w:5.1f}",re.search(r'ms/token: (.*?)weights',s)[1],f"| {mb*N/1000:6.1f} GB, needed {a}, distinct {len(d)} | RSS",re.search(r'peak RSS ([\d.]+)',s)[1],'cpu',re.search(r'(\d+) ms of proc',s)[1],flush=True)
X
done; done; done
