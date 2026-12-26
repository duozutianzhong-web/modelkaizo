# Cost of a pass: weights that every pass reads / bandwidth + experts of n tokens / bandwidth + work per token that is not hidden behind memory + fixed coordination.
import numpy as np
rng=np.random.default_rng(3)
F0=860+417+370+315+130; HEAD=417.; E1=415.8                      # MB: per pass; the head in it; experts of one token
U_=np.array([320,508,664,779,901,996,1099,1179])*(E1/320)         # MB of different experts for 1..8 tokens (recorded, code)
def U(n): return U_[n-1] if n<=8 else U_[7]+(n-8)*80*E1/320*(1 if n<=16 else .8)
# name: read GB/s, ms per token beside memory, ms fixed, ms of a guess beside memory
PC={'cloud 4 vCPU (37)':(37,4.7,2.6,1.6),'DDR4-3200 2ch, 8c AVX2':(43,2.9,2,1.),'DDR5-5600 2ch, 8c VNNI':(75,1.4,1.5,.6),'  same, Ryzen with one CCD':(62,1.4,1.5,.6),'DDR5-8000 2ch, Arrow Lake':(108,1.0,1.5,.6),
    'LPDDR5X-8533 128 bit laptop':(105,2.0,1.5,.8),'256-bit APU, CPU part only':(122,.7,1.5,.5),'4 channels DDR5-6400, 24c':(170,.6,2,.5)}
def pools():
    d={k:np.load(k+'.npy') for k in ('ja0','ja1','code0','code1')}
    t=[(.1,.13,47),(.3,.20,44),(.5,.29,38),(.7,.54,57),(.85,.52,42),(.92,.78,27),(.965,.68,28),(.99,.91,139)]   # second Japanese prompt, temperature 1 (handover/guesses.md)
    d['text1']=np.concatenate([np.tile([0,c,a,1.],(n,1)) for c,a,n in t]); return d
POOL=pools()
def better(D,f):  # a better drafter: every guess loses the share f of its misses
    D=D.copy(); D[:,2]=1-(1-D[:,2])*(1-f); return D
def calibrated(D):  # the engine learns how often a confidence is right; ten bins
    b=np.minimum((D[:,1]*10).astype(int),9); return np.array([D[b==x,2].mean() for x in b])
def run(D,pc,F=F0,dmb=101.,dfix=None,ssd=0.,most=14,passes=4000,cadd=0.,c=None,s=None,E=1.):
    B,c0,s0,d0=pc; c=c0 if c is None else c; s=s0 if s is None else s; d=dmb/B+(d0 if dfix is None else dfix); T=lambda n:F/B+E*U(n)/B+c*n+s; conf=calibrated(D); lam=T(1); 
    for it in range(6):
        N=0;tm=0;n_=0;g_=0
        for _ in range(passes):
            sure=1.; n=1; alive=True; keep=1; t=0.
            while n<=most:
                extra=E*(U(n+1)-U(n))/B+c
                if np.maximum(0,sure*conf*lam-extra).mean()<=d: break
                i=rng.integers(len(D)); t+=d; g_+=1
                if sure*conf[i]*lam<=extra: break
                n+=1; sure*=conf[i]; alive=alive and rng.random()<D[i,2]; keep+=alive
            N+=keep; tm+=t+T(n); n_+=n
        lam=tm/N
    return lam+ssd,N/passes,n_/passes,g_/passes
def copy(pc,most,p=.98,F=F0,c=None):  # long matches; the share p of copied tokens is right
    B,c0,s,_=pc; c=c0 if c is None else c; k=(1-p**(most+1))/(1-p); n=most+1; return (F/B+U(n)/B+c*n+s)/k
