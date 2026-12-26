# what is a better rule for the number of guesses worth? recorded chains, expected number right (over the noise), costs as measured
# policy.py A B G FILE...  : pass of n tokens = A + B n ms, a guess G ms
from chains import *
A,BB,GC=map(float,sys.argv[1:4]); files=sys.argv[4:]
def fit(Z,y,l2=1e-2):
    w=np.zeros(Z.shape[1])
    for _ in range(60): p=1/(1+np.exp(-np.clip(Z@w,-30,30))); w+=np.linalg.solve((Z*(p*(1-p)+1e-9)[:,None]).T@Z+l2*np.eye(len(w)),Z.T@(y-p)-l2*w)
    return w
lg=lambda s:np.log(np.clip(s,1e-4,.9999)/(1-np.clip(s,1e-4,.9999)))
def feats(X,kind):
    s=lg(X['share']); one=np.ones_like(s); d=np.arange(s.shape[1])[None,:]*one; prev=np.c_[np.zeros(len(s)),np.minimum.accumulate(s,1)[:,:-1]]
    return {'share':[one,s],'share+depth+entropy+worst before':[one,s,np.minimum(d,3),X['ent'],prev]}[kind]
bins=lambda p:np.where(p>.98,11,np.where(p>.95,10,np.minimum((p*10).astype(int),9)))
def online(X):  # the engine's bins, learned while going, from hits as seen
    N,D=X['share'].shape; r=np.zeros(12); n=np.zeros(12); C=np.zeros((N,D)); b=bins(X['share']); pr=np.minimum(X['share'],.97)
    for i in range(N):
        C[i]=(r[b[i]]+3*pr[i])/(n[b[i]]+3)
        for d in range(D):
            k=b[i,d]; r[k]*=.98; n[k]*=.98; n[k]+=1; r[k]+=X['hit'][i,d]
            if not X['hit'][i,d]: break
    return C
def cost(n,g): return A+BB*n+GC*g
def play(C,M,lam,rule,V=None):
    N,D=C.shape; sure=np.ones(N); true=np.ones(N); alive=np.ones(N,bool); n=np.ones(N); g=np.zeros(N); kept=np.ones(N); usual=np.sort(C[:,0])
    for d in range(D):
        if rule=='engine': go=alive&(np.maximum(sure[:,None]*usual[None,:]*lam-BB,0).mean(1)>GC)
        elif rule=='value': go=alive&(np.interp(sure,V[0],V[1][d])>0)
        elif rule=='before': go=alive&(sure*C[:,d]*lam-BB-GC>0)   # knows this guess's chance before making it (bound)
        g+=go; s=sure*C[:,d]; add=go&((s*lam-BB+(np.interp(s,V[0],V[1][d+1]) if rule=='value' else 0))>0)
        n+=add; true=np.where(add,true*M[:,d],true); kept+=add*true; sure=np.where(add,s,sure); alive=add
    return cost(n,g),kept,n,g
def value(C,lam):
    D=C.shape[1]; grid=np.linspace(0,1,201); V=np.zeros((D+1,201)); c=np.sort(C.ravel())[::max(1,C.size//500)]
    for d in range(D-1,-1,-1): s=grid[:,None]*c[None,:]; V[d]=np.maximum(np.maximum(s*lam-BB+np.interp(s.ravel(),grid,V[d+1]).reshape(s.shape),0).mean(1)-GC,0)
    return grid,V
def solve(C,M,rule):
    lam=50.
    for _ in range(30): c,k,n,g=play(C,M,lam,rule,value(C,lam) if rule=='value' else None); lam=c.sum()/k.sum()
    return lam,k.mean(),n.mean(),g.mean(),(c-lam*k)/k.mean()
T=[table(load(f)) for f in files]
for i,(f,X) in enumerate(zip(files,T)):
    N,D=X['share'].shape; M=X['gum']; reach=np.c_[np.ones(N),np.cumprod(X['hit'],1)][:,:D]>0; print('==',f.split('/')[-1],N,'chains'); base=None; C={}
    others=[Y for j,Y in enumerate(T) if j!=i] or [X]
    def learned(kind,src):
        Z=[];Y=[]
        for O in src: r=np.c_[np.ones(len(O['hit'])),np.cumprod(O['hit'],1)][:,:D]>0; z=np.stack(feats(O,kind),-1)[r]; Z.append(z); Y.append(O['gum'][r])
        w=fit(np.concatenate(Z),np.concatenate(Y)); return 1/(1+np.exp(-np.clip(np.stack(feats(X,kind),-1)@w,-30,30))),w
    C['share as it is']=np.minimum(X['share'],.97); C['bins, learned on the way (engine)']=online(X)
    for kind in ('share','share+depth+entropy+worst before'): C['logistic on '+kind+', other recordings'],w=learned(kind,others); print('   weights',kind,w.round(2)) if len(T)>1 else 0
    y=M[reach]; ll=lambda c:-(y*np.log(np.clip(c,.005,.995))+(1-y)*np.log(1-np.clip(c,.005,.995))).mean()
    for name,c in C.items():
        for rule in ('engine','value'):
            lam,k,n,g,z=solve(c,M,rule)
            if name.startswith('bins') and rule=='engine': base=(lam,z)
            C[name]=c; globals().setdefault('out',{})[(name,rule)]=(ll(c[reach]),lam,k,n,g,z)
    out2=dict(out); out.clip if False else None
    H=X['hit']; nh=np.cumprod(H,1).sum(1); out2[('knows every right guess beforehand (bound)','')]=(0,(cost(1+nh,nh)).sum()/(1+nh).sum(),1+nh.mean(),1+nh.mean(),nh.mean(),None)
    lam,k,n,g,z=solve(M,M,'value'); out2[('knows each chance exactly (bound)','')]=(ll(M[reach]),lam,k,n,g,z)
    lam0,z0=base; print('   nothing guessed: %.1f ms/token'%cost(1,0))
    for (name,rule),(l,lam,k,n,g,z) in out2.items():
        e='' if z is None else ' +- %.1f'%(100*(z-z0).std()/N**.5/lam0); print('   %-58s %-7s log loss %.3f: %.2f ms/token (speed %+.1f%%%s), kept %.2f of %.2f, %.2f guesses made'%(name,rule,l,lam,100*(lam0/lam-1),e,k,n,g))
