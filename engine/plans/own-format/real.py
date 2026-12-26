# Four experts of the public original: how far is the public 2-bit file from it, and how far would our own trellis be? Error weighted with the public importance matrix (mean square of every input).
import sys,re,numpy as np,time; sys.path.insert(0,'.'); from trellis import train; t0=time.time()
O='../6-data/'; src=open('../../src/iq_tables.h').read()
def grid(n): m=re.search(r'%s\[\d+\]\s*=\s*\{(.*?)\}'%n,src,re.S); return np.array([int(x,0) for x in re.findall(r'0x[0-9a-fA-F]+|\d+',m[1])])
def bitsof(a): return ((a[...,None]>>np.arange(8))&1).reshape(*a.shape[:-1],-1)
def dec(fn,rows,nc):
    ty=fn.split('.')[-1]; b=np.fromfile(fn,np.uint8); nb=rows*nc//256; b=b.reshape(nb,-1); d=b[:,:2].copy().view('<f2').astype('f4')
    if ty=='IQ3_XXS':
        g=grid('kGridIQ3XXS')[b[:,2:66].astype(int)]; mag=np.array([4,12,20,28,36,44,52,62])[(g[...,None]>>(3*np.arange(4)))&7].reshape(nb,256)
        u=b[:,66:98].copy().view('<u4'); s=(u>>28)*2+1; sg=(u[:,:,None]>>(7*np.arange(4,dtype=np.uint32)))&127; x=(sg[...,None]>>np.arange(7,dtype=np.uint32))&1; x=np.concatenate([x,x.sum(3,keepdims=True)&1],3).reshape(nb,256)
        v=d*.25*np.repeat(s,32,1)*mag*(1-2.*x)
    elif ty=='IQ3_S':
        q=b[:,2:66].astype(int); h=bitsof(b[:,66:74]).astype(int); g=grid('kGridIQ3S')[q|h<<8]; mag=(2*((g[...,None]>>(3*np.arange(4)))&7)+1).reshape(nb,256); x=bitsof(b[:,74:106]); sc=b[:,106:110].astype(int); s=1+2*np.stack([sc&15,sc>>4],2).reshape(nb,8); v=d*np.repeat(s,32,1)*mag*(1-2.*x)
    else:
        sh=b[:,2:4].copy().view('<u2').astype(int); l=b[:,4:8].astype(int); lo=np.stack([l&15,l>>4],2).reshape(nb,8); s=(lo|((sh>>(2*np.arange(8)))&3)<<4)-32; c=b[:,8:136].astype(int).reshape(nb,8,16); q=np.concatenate([c&15,c>>4],2).reshape(nb,256); v=d*np.repeat(s,32,1)*np.array([-127,-104,-83,-65,-49,-35,-22,-10,1,13,25,38,53,69,89,113])[q]
    return v.reshape(rows,nc)
def vit(X,T,k,W,h):    # like trellis.viterbi, with a weight per place
    S=1<<(W-k); A=1<<k; N,L=X.shape; J=np.zeros((N,S)); B=np.empty((L,N,S),np.uint8); win=np.arange(1<<W); order=np.argsort(win&(S-1),kind='stable').reshape(S,A); sr=order>>k
    for t in range(L):
        d=h[:,t,None]*(X[:,t,None]-T[None,:])**2; c=J[:,sr]+d[:,order]; b=c.argmin(2); J=np.take_along_axis(c,b[:,:,None],2)[:,:,0]; B[t]=b
    s=J.argmin(1); out=np.empty((N,L),int)
    for t in range(L-1,-1,-1): w=order[s,B[t][np.arange(N),s]]; out[:,t]=w; s=w>>k
    return T[out]
def ours(X,h,T,k,W,g=64):   # scale of every g inputs in steps of a quarter octave, two tries
    r,c=X.shape; Y=X.reshape(r,c//g,g); hh=h.reshape(1,c//g,g); s0=np.sqrt((Y*Y).mean(2)); best=None
    for f in (.93,1.07): 
        s=2.**(np.round(4*np.log2(s0*f))/4); Z=vit((Y/s[...,None]).reshape(r,c),T,k,W,np.broadcast_to(h*1.,X.shape)*np.repeat(s*s,g,1)); Q=Z.reshape(r,c//g,g)*s[...,None]
        e=(hh*(Y-Q)**2).sum(2); best=(e,Q) if best is None else (np.minimum(e,best[0]),None) if 0 else ((e,Q) if e.sum()<best[0].sum() else best)
    return best[1].reshape(r,c)
def err(X,Q,h): return ((X-Q)**2).sum()/(X*X).sum(),(h*(X-Q)**2).sum()/(h*X*X).sum()
np.random.seed(0); TB={(k,W):train(k,W,it=20,tries=3)[1] for k,W in ((2,4),(2,6),(3,4),(3,6))}
acc={}
for l in (5,37):
    for x in (17,200):
        gu=np.load(O+f'gu_{l}_{x}.npy'); M=dict(gate=gu[:512],up=gu[512:],down=np.load(O+f'dn_{l}_{x}.npy'))
        for p,X in M.items():
            import glob; fn=glob.glob(O+f'ud_{p}_{l}_{x}.*')[0]; Q=dec(fn,*X.shape); im=np.load(O+f'im_blk.{l}.ffn_{p}_exps.weight.in_sum2.npy')[x]; n=np.load(O+f'im_blk.{l}.ffn_{p}_exps.weight.counts.npy')[x]; h=im/np.maximum(n,1); h=h/h.mean()
            kur=((X/X.std(1,keepdims=True))**4).mean(); a,b=err(X,Q,h); R=64; Y=X[:R]; o=[f'{fn.split(".")[-1]:8s} plain {a:.4f} weighted {b:.4f}']; acc.setdefault((p,'file'),[]).append(b)
            sp=np.sort(h)[::-1]; 
            for (k,W),T in TB.items(): q=ours(Y,h,T,k,W); a2,b2=err(Y,q,h); o.append(f'{k}b/W{W} {a2:.4f} {b2:.4f}'); acc.setdefault((p,(k,W)),[]).append(b2)
            print(f'layer {l} expert {x:3d} {p:5s} kurtosis {kur:.2f}, places {float(np.ravel(n)[0]):.0f}, 1% of inputs carry {sp[:len(sp)//100].sum()/sp.sum():.0%} |',' | '.join(o),f'{time.time()-t0:.0f}s',flush=True)
for k,v in acc.items(): print(k,'%.4f'%np.mean(v))
