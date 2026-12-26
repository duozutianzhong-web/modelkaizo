# Error of small bit-shift trellises on Gaussian numbers: window of W bits read by one byte shuffle (W=4: 16 entries, 5: 32, 6: 64, 7: 128), k new bits per weight.
import numpy as np,sys,time
rng=np.random.default_rng(1)
def viterbi(X,T,k,W):   # X: sequences x length; free start state (its bits are counted apart)
    S=1<<(W-k); A=1<<k; N,L=X.shape; J=np.zeros((N,S)); B=np.empty((L,N,S),np.uint8 if S<=256 else np.uint16)
    # predecessor states of s': s with (s<<k|a)&(S-1)==s'
    win=np.arange(1<<W); to=win&(S-1); order=np.argsort(to,kind='stable').reshape(S,A); src=order>>k   # windows ending in each state
    for t in range(L):
        d=(X[:,t,None]-T[None,:])**2            # N x 2^W
        c=J[:,src]+d[:,order]                    # N x S x A
        b=c.argmin(2); J=np.take_along_axis(c,b[:,:,None],2)[:,:,0]; B[t]=b
    s=J.argmin(1); out=np.empty((N,L),np.int64)
    for t in range(L-1,-1,-1):
        w=order[s,B[t][np.arange(N),s]]; out[:,t]=w; s=w>>k
    return out,J.min(1).sum()/X.size
def quant(n): 
    from statistics import NormalDist as D
    return np.array([D().inv_cdf((i+.5)/n) for i in range(n)])
def train(k,W,N=96,L=256,it=25,tries=3):
    best=(9,None); n=1<<W
    for tr in range(tries):
        q=quant(n); 
        # subsets: neighbours in value get different next bits, like Ungerboeck's partition; then random shuffles between tries
        A=1<<k; S=n//A
        T=np.empty(n)
        if tr==0:
            for s in range(S): T[(s<<k):(s<<k)+A]=q[np.arange(A)*S+ (int(bin(s)[2:].zfill(W-k)[::-1],2) if W>k else 0)]
        else:
            for s,p in enumerate(rng.permutation(S)): T[(s<<k):(s<<k)+A]=rng.permutation(q[np.arange(A)*S+p])
        for i in range(it):
            X=rng.standard_normal((N,L)); w,e=viterbi(X,T,k,W); cnt=np.bincount(w.ravel(),minlength=n); sm=np.bincount(w.ravel(),X.ravel(),minlength=n); T=np.where(cnt>0,sm/np.maximum(cnt,1),rng.standard_normal(n))
        X=rng.standard_normal((N*2,L)); _,e=viterbi(X,T,k,W)
        if e<best[0]: best=(e,T)
    return best
if __name__=='__main__':
    t0=time.time()
    for k,Ws in ((1,(1,3,4,5,6,7)),(2,(2,3,4,5,6,7)),(3,(3,4,5,6,7))):
        for W in Ws:
            e,T=train(k,W,it=20 if W<7 else 14,tries=3 if W<7 else 2); r=-.5*np.log2(e); print(f'k={k} W={W} states={1<<(W-k):3d} MSE={e:.4f}  worth {r:.2f} bits, limit {2.**(-2*k):.4f}   {time.time()-t0:.1f}s',flush=True)
