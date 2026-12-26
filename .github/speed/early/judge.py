# judges the recordings of rec: python3 judge.py OUT...   (numpy; about 3 GB of RAM for 9,000 words)
# 1. how early does the model know the next word, above all where the look-ahead block failed?   2. what does a small matrix gain that feeds the block's guess with states it does not see?
import sys, time, numpy as np
rng=np.random.default_rng(0); t0=time.time(); DRAWS=32; K=20; CUT=.95
A=[];S=[];words=None
for nf,f in enumerate(sys.argv[1:]):
    h=np.fromfile(f,np.int32,3); assert h[0]==0x52454131; D,L=int(h[1]),int(h[2]); lay=np.fromfile(f,np.int32,3+L)[3:].tolist(); rec=np.dtype([('a','<i4',8),('s','<f2',(4+L,D))]); r=np.fromfile(f,rec,offset=4*(3+L)); a=r['a'].copy(); a[:,0]+=1000*nf; a[a[:,7]>=0,7]+=sum(len(x) for x in A); A.append(a); S.append(r['s'])
    n=int(np.fromfile(f+'.words',np.int32,1)[0]); i=np.fromfile(f+'.words',np.int32,1+n)[1:]; w=np.fromfile(f+'.words',np.float16,offset=4*(1+n)).reshape(n,D).astype(np.float32)
    if words is None: words,W=i,w
    else: u,k=np.unique(np.r_[words,i],return_index=True); words,W=u,np.r_[W,w][k]
A=np.concatenate(A); S=np.concatenate(S).transpose(1,0,2); N=len(A); reply,code,depth,fed,nxt,drawn,hasw,prev=A.T; X=lambda k:S[k].astype(np.float32); T,B,NG,WR=0,1,2,3
print(N,'words,',len(np.unique(reply)),'replies, code',int(code.sum()),'| head rows',len(words),'| layers',lay)
def pick(l):   # the drawn choice: top 20, then 95%; ids into `words`
    o=np.argpartition(-l,K,1)[:,:K]; v=np.take_along_axis(l,o,1); s=np.argsort(-v,1,kind='stable'); o=np.take_along_axis(o,s,1); v=np.take_along_axis(v,s,1).astype(np.float64); p=np.exp(v-v[:,:1]); c=np.cumsum(p,1)-p; p[c>=CUT*p.sum(1,keepdims=True)]=0; return o,p/p.sum(1,keepdims=True)
def choices(H,step=512): r=[pick(H[i:i+step]@W.T) for i in range(0,len(H),step)]; return np.concatenate([x[0] for x in r]),np.concatenate([x[1] for x in r])
TO,TP=choices(X(T)); SEEDS=rng.integers(1,2**31,N)
def compare(QO,QP,rows):   # per row: chance of the same draw with the same noise; same best word; share given to its own best word
    m=np.empty(len(rows)); g=QO[:,0]==TO[rows,0]
    for j,i in enumerate(rows):
        u,k=np.unique(np.r_[TO[i],QO[j]],return_inverse=True); E=-np.log(-np.log(np.random.default_rng(SEEDS[i]).random((DRAWS,len(u))))); a=np.full(len(u),-np.inf); b=a.copy()
        with np.errstate(divide='ignore'): a[k[:K]]=np.log(TP[i]); b[k[K:]]=np.log(QP[j])
        m[j]=(np.argmax(a+E,1)==np.argmax(b+E,1)).mean()
    return m,g,QP[:,0]
rs=np.unique(reply); kind=np.array([code[reply==r][0] for r in rs]); fold=np.zeros(N,int); FO=min(4,max(2,min((kind==0).sum() or 9,(kind==1).sum() or 9)))
for q in (0,1):
    for j,r in enumerate(rs[kind==q]): fold[reply==r]=j%FO
failed=drawn!=nxt; every=np.arange(N); se=lambda x:x.std()/max(1,len(x))**.5
def gram(F,rows): Z=F[rows]; mu=Z.mean(0); return mu,1/max(1e-9,((Z-mu)**2).sum(1).mean())
def fit(src,target,rows,test,lams=(.1,.3,1.,3.),low=0):   # ridge on several sources, each brought to the same size; strength by the last sixth of the training words
    n=len(rows); C=np.zeros((n,n),np.float32); Ct=np.zeros((len(test),n),np.float32)
    for F in src: mu,sc=gram(F,rows); a=F[rows]-mu; C+=sc*(a@a.T); Ct+=sc*((F[test]-mu)@a.T)
    my=target[rows].mean(0); Y=target[rows]-my; cut=n*5//6; best=None; C/=len(src); Ct/=len(src)
    for l in lams: e=((Y[cut:]-C[cut:,:cut]@np.linalg.solve(C[:cut,:cut]+l*np.eye(cut,dtype=np.float32),Y[:cut]))**2).sum(); best=min(best or (e,l),(e,l))
    al=np.linalg.solve(C+best[1]*np.eye(n,dtype=np.float32),Y); P=Ct@al
    if low: Q=C@al; U=np.linalg.eigh(Q.T@Q)[1][:,::-1][:,:low]; P=P@U@U.T
    return my+P,best[1]
print('\n1. NEXT WORD NAMED EARLY. right: same draw as the end of the model with the same noise; "failed": only places where the block\'s drawn guess was wrong (%d text, %d code)'%((failed&(code==0)).sum(),(failed&(code==1)).sum()))
BEST={}; GAIN={}
def line(name,m,g,p,rows):
    if name[:5]=='layer': BEST[name]=[m[(code[rows]==q)&failed[rows]].mean() if ((code[rows]==q)&failed[rows]).any() else 0 for q in (0,1)]
    o=[]
    for q in (0,1):
        c=code[rows]==q; f=c&failed[rows]
        if c.sum()<5 or f.sum()<3: o.append('-'); continue
        sure=f&(p>=.9); o.append('all %.3f failed %.3f | where it gives its best word 90%%: %.3f of the failed, right there %.3f (all places %.3f, right %.3f)'%(m[c].mean(),m[f].mean(),sure.sum()/f.sum(),m[sure].mean() if sure.any() else 0,(c&(p>=.9)).sum()/c.sum(),m[c&(p>=.9)].mean() if (c&(p>=.9)).any() else 0))
    print('  %-22s text: %s\n  %-22s code: %s'%(name,o[0],'',o[1]),flush=True)
qo,qp=choices(X(B)); line('block',*compare(qo,qp,every),every); t=X(T)
for k,l in enumerate(lay):
    F=X(4+k); qo,qp=choices(F); line('layer %d as it is'%l,*compare(qo,qp,every),every); O=np.empty_like(F)
    for j in range(FO): r,e=np.nonzero(fold!=j)[0],np.nonzero(fold==j)[0]; r=r if len(r)<=4000 else np.sort(rng.choice(r,4000,replace=False)); P,_=fit([F],t-F,r,e); O[e]=F[e]+P
    qo,qp=choices(O); line('layer %d trained'%l,*compare(qo,qp,every),every)
print('  (%.0f s)'%(time.time()-t0))
print('\n2. GAIN OF A SMALL MATRIX in front of the guess head, on replies it has not seen. Points of right draws against the block as it is')
b=X(B); PREV=np.where(prev>=0,prev,0); mid=lambda k:X(k)[PREV]
some=[k for k,l in enumerate(lay) if l in (lay[1%L],lay[L//2],lay[-2] if L>1 else lay[0])]
sets={'only the mean':None,'the block\'s own state':[b],'+ middle layers of the word before':[b]+[mid(4+k) for k in some],'+ last layer of the word before':[b,mid(T)],'+ n-gram value of the word':[b,X(NG)],'all of these':[b,mid(T),X(NG)]+[mid(4+k) for k in some]}
for d in (1,2):
    use=np.nonzero((depth==d)&(prev>=0))[0]
    if len(use)<40: continue
    qo,qp=choices(b[use]); base=compare(qo,qp,use)[0]; act=(drawn==nxt)[use]; both=lambda x:' '.join('%s %+.3f +- %.3f'%(n,x[code[use]==q].mean(),se(x[code[use]==q])) for q,n in ((0,'text'),(1,'code')) if (code[use]==q).any())
    print('guess %d: %d places; right in the engine %s; block with all words of the lists instead of the 65,536 of the engine: %s'%(d,len(use),both(act*1.).replace('+',''),both(base).replace('+','')))
    def tried(name,src,low=0):
        O=np.empty((len(use),D),np.float32); ls=[]
        for j in range(FO):
            r,e=use[fold[use]!=j],np.nonzero(fold[use]==j)[0]; r=r if len(r)<=4000 else np.sort(rng.choice(r,4000,replace=False))
            if src is None: O[e]=b[use[e]]+(t-b)[r].mean(0); continue
            P,l=fit(src,t-b,r,use[e],low=low); O[e]=b[use[e]]+P; ls.append(l)
        m=compare(*choices(O),use)[0]; GAIN[(d,name)]=[(m-base)[code[use]==q].mean() if (code[use]==q).any() else 0 for q in (0,1)]; print('   %-46s %s %s'%(name,both(m-base),ls),flush=True); return m
    for n,s in sets.items(): full=tried(n,s)
    tried('all of these, rank 128',sets['all of these'],128)
    if d==1:
        w=hasw[use]==1; m=tried('all and the row behind the wrong guess',sets['all of these']+[X(WR)]); print('     after a wrong guess (%d places): all %s; with that row %s'%(w.sum(),*('%+.3f +- %.3f'%((x-base)[w].mean(),se((x-base)[w])) for x in (full,m))))
print('  (%.0f s)'%(time.time()-t0))
print('\n3. VERDICT')
up={k:v for k,v in BEST.items() if int(k.split()[1])<=26*max(lay+[36])/36}
if up: k=max(up,key=lambda x:min(up[x])); print('early name: best up to layer 26 is "%s": right at %.3f (text) and %.3f (code) of the places where the look-ahead failed; needed 0.90: %s'%(k,*up[k],'GO ON' if min(up[k])>=.9 else 'DEAD'))
for d in (1,2):
    o={k:v for k,v in GAIN.items() if k[0]==d}
    if o: k=max(o,key=lambda x:sum(o[x])); print('small matrix, guess %d: best is "%s": %+.3f (text) %+.3f (code); needed +0.040: %s; the block\'s own state alone gives %+.3f %+.3f'%(d,k[1],*o[k],'GO ON' if max(o[k])>=.04 else 'DEAD',*GAIN[(d,"the block's own state")]))
