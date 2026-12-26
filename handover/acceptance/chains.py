# reads recordings of rec.cpp; per chain and depth: share of the guess, chance to be right under each way of coupling, block verification
import sys; sys.path.insert(0,sys.path[0]); from couple import *
dt=np.dtype([('l','<f4'),('i','<i4')])
def load(f):
    b=open(f,'rb').read(); o=0; R=[]
    while o+12<=len(b):
        m,D,tok=struct.unpack_from('<3i',b,o); assert m==0x5ACE; o+=12; need=D*(16+512)+12+(D+1)*196+8
        if o+need>len(b): break
        r=dict(tok=tok,g=[],t=[])
        for d in range(D): k,p,z,ms=struct.unpack_from('<i3f',b,o); o+=16; r['g'].append((k,p,z,ms,np.frombuffer(b,dt,32,o),np.frombuffer(b,dt,32,o+256))); o+=512
        r['ms'],r['mb'],r['wait']=struct.unpack_from('<3f',b,o); o+=12
        for d in range(D+1): z,=struct.unpack_from('<f',b,o); r['t'].append((z,np.frombuffer(b,dt,24,o+4))); o+=196
        r['keep'],r['next']=struct.unpack_from('<2i',b,o); o+=8; R.append(r)
    return R
def at(ids,v,k): j=np.searchsorted(ids,k); return v[j] if j<len(ids) and ids[j]==k else 0.
def table(R,exact=False,T=1.):
    D=len(R[0]['g']); N=len(R); X={k:np.zeros((N,D)) for k in ('share','gum','max','over','gumover','hit','ent')}; B=np.zeros((N,D,D+1)); one=[]
    for n,r in enumerate(R):
        pb=1.; hs=[]; ok=True
        for d in range(D):
            k,_,_,_,quick,full=r['g'][d]; g=full if exact else quick; z,t=r['t'][d]
            qs=nucleus(g['l'][np.argsort(-g['l'],kind='stable')],T=T); order=np.argsort(-g['l'],kind='stable')[:20]
            ids,p,q=join(t['i'][:20],nucleus(t['l'],T=T),g['i'][order],qs); G=gumbel(p,q)
            X['over'][n,d]=np.minimum(p,q).sum(); X['gumover'][n,d]=G.sum(); px,qx=at(ids,p,k),at(ids,q,k); X['share'][n,d]=qx
            X['gum'][n,d]=at(ids,G,k)/qx if qx else 0; X['max'][n,d]=min(1,px/qx) if qx else 0; X['ent'][n,d]=-(q[q>0]*np.log(q[q>0])).sum()
            ok=ok and r['keep']>d+1 or (ok and r['keep']==d+1 and False); X['hit'][n,d]=r['keep']>d+1
            # block verification: h_i after i accepted guesses, for a block that would go on at i (needs q_{i+1}), and p_i for one that ends at i
            h=np.maximum(pb*p-q,0).sum(); hs.append(h/(h+1-pb) if pb<1 or h>0 else 1.)   # h_d with d guesses before
            pb=min(1.,pb*px/qx) if qx else 0.
            for e in range(d+1): B[n,d,e]=hs[e]
            B[n,d,d+1]=pb
    # expected length with K guesses: tau>=i iff any of i..K accepted
    L=np.zeros((N,D))
    for K in range(1,D+1):
        no=np.ones(N); e=np.zeros(N)
        for i in range(K,0,-1): no*=1-B[:,K-1,i]; e+=1-no
        L[:,K-1]=e
    X['block']=L; return X
if __name__=='__main__':
    for f in sys.argv[1:]:
        R=load(f); X=table(R); N,D=X['gum'].shape; c=lambda a:np.cumsum(np.cumprod(a,1),1); print('==',f.split('/')[-1],N,'passes; kept',np.mean([r['keep'] for r in R]).round(3),'; pass %.0f ms, %.0f MB, wait %.0f ms; guess %.1f ms (medians)'%(*np.median([[r['ms'],r['mb'],r['wait']] for r in R],0),np.median([g[3] for r in R for g in r['g']])))
        g,m,b=c(X['gum']),c(X['max']),X['block']; reach=np.c_[np.ones(N),np.cumprod(X['gum'],1)][:,:D]
        print('  first guess: shared noise %.3f, best possible (overlap) %.3f'%(X['gumover'][:,0].mean(),X['over'][:,0].mean())); w=reach/reach.sum(); print('  all guesses reached: shared noise %.3f, overlap %.3f'%((X['gumover']*w).sum(),(X['over']*w).sum()), ' per depth',((X['gumover']*reach).sum(0)/reach.sum(0)).round(2))
        for K in (1,2,3,4,6,8):
            if K<=D: print('  %d guesses: right shared noise %.3f (seen %.3f) | token by token, optimal %.3f | block %.3f'%(K,g[:,K-1].mean(),np.mean([min(r['keep']-1,K) for r in R]),m[:,K-1].mean(),b[:,K-1].mean()), ' block over shared noise, tokens per pass %+.1f%% +- %.1f'%(100*((1+b[:,K-1].mean())/(1+g[:,K-1].mean())-1),100*(b[:,K-1]-g[:,K-1]).std()/N**.5/(1+g[:,K-1].mean())))
        E=table(R,True); print('  exact head for the guess: overlap of the first guess %.3f, all reached %.3f; right guess missing from the 32: %.3f of true tokens'%(E['over'][:,0].mean(),(E['over']*w).sum(),np.mean([1-sum(nucleus(r['t'][0][1]['l'])[np.isin(r['t'][0][1]['i'][:20],r['g'][0][4]['i'])]) for r in R])))
