# exact proof for the output head: how many rows can still be among the best 20 when only some bits of each row were read
import numpy as np, sys, time
raw=np.memmap('/home/user/models/qwen4/moe.gguf',np.uint8,'r'); sys.path.insert(0,'../ref')
from gguf import GGUFReader
t=[t for t in GGUFReader('/home/user/models/qwen4/moe.gguf').tensors if t.name=='output.weight'][0]; raw=t.data.reshape(248320,-1,210)
D=2048;V=248320
def decode(a):
    a=np.array(a); n=a.shape[0]; ql=a[:,:,:128].reshape(n,8,2,64); qh=a[:,:,128:192].reshape(n,8,2,32); sc=a[:,:,192:208].view(np.int8).astype(np.float32); d=a[:,:,208:210].copy().view(np.float16).astype(np.float32); q=np.empty((n,8,2,128),np.int8)
    for k in range(4): lo=(ql[:,:,:,32*(k%2):32*(k%2)+32]>>(4*(k//2)))&15; hi=(qh>>(2*k))&3; q[:,:,:,32*k:32*k+32]=(lo|(hi<<4)).astype(np.int8)-32
    return q.reshape(n,D),(np.repeat(sc,16,axis=2).reshape(n,8,256)*d).reshape(n,D)
hc,hj=[np.fromfile(f'../hh_{p}.bin',np.float32).reshape(-1,D) for p in ('code','ja')]
print(hc.shape,hj.shape,'norms',np.linalg.norm(hc,axis=1).mean(),np.linalg.norm(hj,axis=1).mean(), 'neighbours equal?',np.abs(hc[0]-hc[1]).max())
tr=np.concatenate([hc[:200],hj[:200]]); H=np.concatenate([hc[-40::2],hj[-40::2]]); n=len(H); st=8192
# pass 1: exact scores, W'W
G=np.zeros((D,D)); top=np.full((n,20),-1e9,np.float32); sd=0; wn=0; t0=time.time()
for i in range(0,V,st):
    q,s=decode(raw[i:i+st]); w=q*s; G+=8*(w[::8].T@w[::8]); x=H@w.T; sd+=(x**2).sum(1); wn+=(w**2).sum(); top=-np.sort(-np.concatenate([top,x],1),axis=1)[:,:20]
k20=top[:,19:20]; print('best %.1f 20th %.1f rms of all %.2f; |w| %.2f |h| %.1f; %.0fs'%(top[:,0].mean(),k20.mean(),np.sqrt(sd/V).mean(),np.sqrt(wn/V),np.linalg.norm(H,axis=1).mean(),time.time()-t0),flush=True)
C=(tr.T@tr).astype(np.float64)/len(tr); e,Q=np.linalg.eigh(C); Q=Q[:,::-1].astype(np.float32); th={'20th best':k20,'best - 8':top[:,:1]-8,'best':top[:,:1]}
print('left of |h| outside the first K directions of other states:',{K:round(float((np.linalg.norm(H-(H@Q[:,:K])@Q[:,:K].T,axis=1)/np.linalg.norm(H,axis=1)).mean()),2) for K in (16,32,64,128,256)},flush=True)
left={}; un={}; B=32; W32=64; hp={K:H-(H@Q[:,:K])@Q[:,:K].T for K in (0,64,128)}; nh={K:np.linalg.norm(v.reshape(n,B,W32),axis=2) for K,v in hp.items()}
for i in range(0,V,st):
    q,s=decode(raw[i:i+st:8]); w=q*s
    for b in (2,3,4):
        z=1<<(6-b); ro=((q.astype(np.int16)+32)//z*z+(z-1)/2-32)*s; e=(w-ro).astype(np.float32); ap=H@ro.T.astype(np.float32)
        for K in (0,64,128):
            r=e-(e@Q[:,:K])@Q[:,:K].T; up=ap+(H@Q[:,:K])@(e@Q[:,:K]).T+nh[K]@np.linalg.norm(r.reshape(len(w),B,W32),axis=2).T
            for t,k in th.items(): m=up>=k; left[b,K,t]=left.get((b,K,t),0)+8*m.sum(1); un[b,K,t]=un.get((b,K,t),0)+8*np.array([m[a:a+5].any(0).sum() for a in (0,5,10,15)]) if n==20 else un.get((b,K,t),0)+8*np.array([m[a:a+5].any(0).sum() for a in range(0,n,5)])
for b in (2,3,4):
    for K in (0,64,128): mb=(b*D/8+16+32+K)*V/1e6; print(f'{b} bits + {K} directions, {mb:.0f} MB; share of rows left (one token / five together):',{t:f'{100*left[b,K,t].mean()/V:.2f}% / {100*un[b,K,t].mean()/V:.2f}%' for t in th},flush=True)
