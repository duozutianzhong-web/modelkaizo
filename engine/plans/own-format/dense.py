# Slices of the fixed matrices of the public original: error of today's formats and of small trellises, plain and weighted with the public importance matrix where there is one.
import numpy as np,time,contextlib,io,os
from trellis import train
import re; src=open('real.py').read(); ns={}
code=src[:src.index("np.random.seed(0)")]; exec(code,ns); ours,err=ns['ours'],ns['err']; O='../6-data/'; t0=time.time()
def sc(X,n,block,sym,sb):   # scalar formats with search over the scale
    r,c=X.shape; x=X.reshape(-1,block); best=np.full(len(x),1e9); Q=np.zeros_like(x)
    lo=np.minimum(x.min(1),0) if not sym else -np.abs(x).max(1); hi=x.max(1) if not sym else np.abs(x).max(1)
    for f in np.linspace(.7,1.05,12):
        s=np.maximum((hi-lo)*f/(n-1),1e-12); o=lo*f; q=np.clip(np.round((x-o[:,None])/s[:,None]),0,n-1)*s[:,None]+o[:,None]; e=((x-q)**2).sum(1); b=e<best; best[b]=e[b]; Q[b]=q[b]
    return Q.reshape(r,c)
np.random.seed(0); TB={(k,W):train(k,W,it=16,tries=2)[1] for k,W in ((2,6),(3,6),(4,6))}
for n,today,h in (('qkv_5',('Q5_K',32,32,0),'blk.5.attn_qkv_gate'),('out_5',('Q8_0',255,32,1),'blk.5.ssm_out'),('head',('Q6_K',64,16,1),'output'),('hcup_5',('Q8_0',255,32,1),None),('router_5',('bf16',0,0,0),None)):
    X=np.load(O+n+'.npy').astype('f8')[:256]; im=O+f'im_{h}.weight.in_sum2.npy'; H=np.ones(X.shape[1])
    if h and os.path.exists(im): H=np.load(im).reshape(-1)[:X.shape[1]].astype('f8'); H=H/H.mean(); tag='imatrix'
    else: tag='no imatrix'
    rs=np.sqrt((X*X).mean(1)); kur=((X/X.std(1,keepdims=True))**4).mean(); o=[]
    if today[1]: a,b=err(X,sc(X,today[1],today[2],today[3],0),H); o.append(f'{today[0]} {a:.5f} {b:.5f}')
    for (k,W),T in TB.items(): a,b=err(X[:64],ours(X[:64],H,T,k,W),H); o.append(f'{k}b/W{W} {a:.4f} {b:.4f}')
    sp=np.sort(H)[::-1]; print(f'{n:9s} {X.shape} kurtosis {kur:.1f}, row size spread {rs.max()/rs.min():.1f}, {tag}, 1% of inputs carry {sp[:max(1,len(sp)//100)].sum()/sp.sum():.0%} |',' | '.join(o),f'{time.time()-t0:.0f}s',flush=True)
