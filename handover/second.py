# how often is the runner-up of a guess (temperature 1, shared noise) the right token?
import sys; from pool import *
for f in ('ja','code'):
    a1=a2=n=0
    for at,g,t in load(f'../gum/{f}.bin'):
        ti,tp=probs(t); gi,gp=probs(g); ids=np.union1d(ti,gi); E=-np.log(-np.log(rng.random((64,len(ids))))); pos={x:j for j,x in enumerate(ids)}
        def lg(i,p): L=np.full(len(ids),-1e9); q=p>0; L[[pos[x] for x in i[q]]]=np.log(p[q]); return L
        a=np.argmax(lg(ti,tp)+E,1); o=np.argsort(-(lg(gi,gp)+E),1); a1+=(o[:,0]==a).mean(); a2+=(o[:,1]==a).mean() if len(ids)>1 else 0; n+=1
    print(f,'first %.3f, runner-up %.3f'%(a1/n,a2/n))
