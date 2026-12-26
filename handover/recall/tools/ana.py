# ana.py DUMP [show KINDS]: how well the ranking and the thresholds work
import sys,collections
Q=[]
for r in open(sys.argv[1],encoding='utf8',errors='replace',newline='\n').read().split('\x1d'):
    f=r.split('\x1f')
    if not f[0].startswith('Q '): continue
    k,q=f[0][2:].split('\t',1); W=[tuple(map(float,x.split()[1:4])) for x in f[1:] if x.startswith('w ')]; C=[]
    for x in f[1:]:
        if x.startswith('c '): _,m,s,a,e,b,t=x.split(' ',6); C.append((float(s),int(m),int(a),int(e),b,t))
    Q.append((k,q,W,C))
by=collections.defaultdict(list)
for q in Q: by[q[0]].append(q)
def al(W,u): return sum(v*(1 if n else u) for v,n,_ in W)
for k in sorted(by):
    ql=by[k]
    if k in 'npr': print(k,len(ql),'top/all:',' '.join(f'{(c[0][0]/al(w,.5) if c else 0):.2f}' for _,_,w,c in ql[:40])); print('   top:',' '.join(f'{(c[0][0] if c else 0):.0f}' for _,_,w,c in ql[:40])); continue
    r=[]
    for _,_,w,c in ql:
        if k=='m': continue
        r.append(next((i for i,x in enumerate(c) if x[1]&1),99))
    if r: print(k,len(ql),*(f'@{n} {100*sum(x<n for x in r)/len(r):.0f}%' for n in(1,2,3,5,8,12,20,40)))
if len(sys.argv)>3:
    for k in sys.argv[3]:
        for _,q,w,c in by[k]:
            i=next((i for i,x in enumerate(c) if x[1]&1),99)
            if (k in 'npr' and c and c[0][0]>.3*al(w,.5)) or (k not in 'npr' and i>0):
                print(f'\n[{k}] {q[:120]} rank {i} all {al(w,.5):.1f}  words',' '.join(f'{v:.1f}/{n:.0f}' for v,n,_ in w[:40]))
                for j in sorted({0,1,i}&set(range(len(c)))): print(f'    {j}: {c[j][0]:.1f} {c[j][3]-c[j][2]} {c[j][4][:40]}',c[j][5][:220].replace('\n','/'))
