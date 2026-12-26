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
C=(tr.T@tr).astype(np.float64)/len(tr); lam=.1*np.trace(C)/D
def root(M): e,U=np.linalg.eigh(M); e=np.maximum(e,1e-9*e.max()); return (U*np.sqrt(e))@U.T,(U/np.sqrt(e))@U.T
S,Si=root(C+lam*np.eye(D)); e,U=np.linalg.eigh(S@G@S); U=U[:,::-1]; PW=(S@U).astype(np.float32); PH=(Si@U).astype(np.float32); sg=np.sqrt(e[::-1]/V)   # w.h = (w PW).(h PH); PW'... coordinates of w have rms sg
HR=H@PH; print('share of |rotated w||h| energy in the first 64/128/256/512/1024 dims',[round(float((HR[:,:k]**2*sg[:k]**2).sum()/(HR**2*sg**2).sum()),3) for k in (64,128,256,512,1024)],flush=True)
B=32; W32=D//B  # blocks of 64 dims
hrms=np.sqrt((HR**2).mean(0)); imp=(sg*hrms).reshape(B,W32); imp=np.sqrt((imp**2).sum(1))   # how much a block matters
def alloc(total):  # bits per block: greedy, error of a block ~ sg*2^-b, bound = sum of |res_b||h_b|
    b=np.zeros(B,int); hb=np.sqrt((hrms.reshape(B,W32)**2).sum(1)); wb=np.sqrt((sg.reshape(B,W32)**2).sum(1)); cost=lambda b:wb*hb*np.where(b==0,1,1.0*2.0**-b*1.1)
    for _ in range(int(total*B)): g=cost(b)-cost(b+1); g[b>=8]=0; b[np.argmax(g)]+=1
    return b
plans={f'rot {x}':alloc(x) for x in (1.0,1.5,2.0,2.5,3.0)}; print({k:v.tolist() for k,v in plans.items()},flush=True)
def quant(X,b):  # X rows x 64 dims, one scale per row and block
    if b==0: return np.zeros_like(X)
    m=np.abs(X).max(1,keepdims=True)+1e-30; q=2**(b-1); best=None
    if b==1: s=np.abs(X).mean(1,keepdims=True); return np.where(X>=0,s,-s)
    for f in (1.,.8,.65,.5): s=m*f/(q-.5); Z=(np.clip(np.round(X/s-.5),-q,q-1)+.5)*s; er=((Z-X)**2).sum(1,keepdims=True); best,be=(Z,er) if best is None else (np.where(er<be,Z,best),np.minimum(er,be))
    return best
names=['top 3 bits','top 4 bits','top 5 bits']+list(plans); left={k:np.zeros(n) for k in names}; l6={k:np.zeros(n) for k in names}; bs={k:[] for k in names}; es={k:[] for k in names}
nh=np.linalg.norm(H.reshape(n,B,W32),axis=2); nr=np.linalg.norm(HR.reshape(n,B,W32),axis=2); sub=range(0,V,st)  # every 8th row, counted 8 times 
for i in sub:
    q,s=decode(raw[i:i+st:8]); w=q*s; x=H@w.T; wr=w@PW
    def rec(k,ap,bd): left[k]+=8*(ap+bd>=k20).sum(1); bs[k].append(bd.mean()); es[k].append(((x-ap)**2).mean()); l6[k]+=8*(ap+7*np.sqrt(((x-ap)**2).mean(1,keepdims=True))>=k20).sum(1)
    for b in (3,4,5):
        z=1<<(6-b); ro=((q.astype(np.int16)+32)//z*z+(z-1)/2-32)*s; er=np.linalg.norm((w-ro).reshape(len(w),B,W32),axis=2); rec(f'top {b} bits',H@ro.T.astype(np.float32),nh@er.T)
    for k,v in plans.items():
        Z=np.concatenate([quant(wr[:,j*W32:(j+1)*W32],v[j]) for j in range(B)],1); er=np.linalg.norm((wr-Z).reshape(len(w),B,W32),axis=2); rec(k,HR@Z.T,nr@er.T)
for k in names:
    bits=int(k[4]) if k[0]=='t' else plans[k].mean(); mb=(bits*D/8+ (16 if k[0]=='t' else 64)+ (32))*V/1e6
    print(f'{k:11s} {bits:.2f} bits, {mb:4.0f} MB; error sd {np.sqrt(np.mean(es[k])):.2f}, bound {np.mean(bs[k]):.1f}; rows left, proof: median {np.median(left[k]):.0f} mean {left[k].mean():.0f} worst {left[k].max():.0f}; (7 sd, no proof: {l6[k].mean():.0f})',flush=True)
