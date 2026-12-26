# exact law of the first two tokens under each rule, by enumeration on random trees of 3 tokens: which rules keep the distribution, and how many guesses they keep
import numpy as np, itertools
V=3; rng=np.random.default_rng(1); R=range(V)
def rnd(): return rng.dirichlet(np.full(V,.7))
def run(rule):
    p={():rnd()}; q={():rnd()}
    for a in R: p[a,]=rnd(); q[a,]=rnd()
    for a in R:
        for b in R: p[a,b]=rnd()
    want=np.array([[p[()][a]*p[a,][b] for b in R] for a in R]); out=np.zeros((V,V)); kept=0.
    def emit(prefix,w,law):   # prefix accepted, next token from law, then freely from p until there are two tokens
        nonlocal kept; kept+=w*len(prefix)
        if len(prefix)>=2: out[prefix[:2]]+=w; return
        for y in R:
            z=prefix+(y,)
            if len(z)==2: out[z]+=w*law[y]
            else:
                for u in R: out[y,u]+=w*law[y]*p[y,][u]
    res=lambda a,b: (lambda r: r/r.sum() if r.sum()>0 else np.full(V,1/V))(np.maximum(a-b,0))
    for a in R:
        if rule=='token, decided after seeing the guess' and q[()][a]<.4: emit((),q[()][a],p[()]); continue
        for b in R:
            w=q[()][a]*q[a,][b]
            if rule=='block':
                p1=min(1,p[()][a]/q[()][a]); h1=np.maximum(p1*p[a,]-q[a,],0).sum(); h1=h1/(h1+1-p1) if h1+1-p1>0 else 1; p2=min(1,p1*p[a,][b]/q[a,][b])
                emit((a,b),w*p2,p[a,b]); emit((a,),w*(1-p2)*h1,res(p1*p[a,],q[a,])); emit((),w*(1-p2)*(1-h1),res(p[()],q[()]))
            else:
                p1=min(1,p[()][a]/q[()][a]); p2=min(1,p[a,][b]/q[a,][b]); emit((a,b),w*p1*p2,p[a,b]); emit((a,),w*p1*(1-p2),res(p[a,],q[a,])); emit((),w*(1-p1),res(p[()],q[()]))
    g1=sum(1/sum(max(p[()][y]/p[()][x],q[()][y]/q[()][x]) for y in R) for x in R); g2=sum(1/sum(max(p[()][y]/p[()][x],q[()][y]/q[()][x]) for y in R)*sum(1/sum(max(p[x,][y]/p[x,][z],q[x,][y]/q[x,][z]) for y in R) for z in R) for x in R)
    return abs(out-want).max(),kept,g1+g2
for rule in ('token','block','token, decided after seeing the guess'):
    a=np.array([run(rule) for _ in range(300)]); print('%-40s largest error of the law %.1e; guesses kept of 2: %.3f (shared noise on such trees: %.3f)'%(rule,a[:,0].max(),a[:,1].mean(),a[:,2].mean()))
