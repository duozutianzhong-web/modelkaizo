# guesses recorded with the prefix right: confidence of the drawn guess, chance that it is right, by text and temperature
import numpy as np, struct, sys
sys.argv=['x']; exec(open('../gum.py').read().split("for f in sys.argv")[0])
rng=np.random.default_rng(2)
def pool(f,T,N=64):
    out=[]
    for at,g,t in load(f):
        ti,tp=probs(t); gi,gp=probs(g)
        if T==0: out.append((at,gp0(g),float(ti[0]==gi[0]),float(ti[0]==gi[0]))); continue
        ids=np.union1d(ti,gi); E=-np.log(-np.log(rng.random((N,len(ids))))); pos={x:j for j,x in enumerate(ids)}
        def lg(i,p): L=np.full(len(ids),-1e9); q=p>0; L[[pos[x] for x in i[q]]]=np.log(p[q]); return L
        a=np.argmax(lg(ti,tp)+E,1); b=np.argmax(lg(gi,gp)+E,1); G=np.exp(lg(gi,gp)); q=np.zeros(len(ids)); 
        out.append((at,float(G[b].mean()),float((a==b).mean()),float(tp.max())))
    return np.array(out)
def gp0(g): i,p=probs(g,cut=1); return float(p[0])
if __name__=='__main__':
    for f in ('ja','code'):
        for T in (0,1):
            D=pool(f'../gum/{f}.bin',T); print(f,'T',T,len(D),'right %.3f'%D[:,2].mean(),'by depth',[round(D[D[:,0]==d,2].mean(),2) for d in range(6) if (D[:,0]==d).sum()>8], 'mean largest share of the true one %.2f'%D[:,3].mean(),
              'by confidence',[(round(float(D[m,2].mean()),2),int(m.sum())) for lo,hi in ((0,.3),(.3,.6),(.6,.8),(.8,.9),(.9,.95),(.95,1.01)) for m in [(D[:,1]>=lo)&(D[:,1]<hi)] if m.any()])
            np.save(f'{f}{T}.npy',D)
