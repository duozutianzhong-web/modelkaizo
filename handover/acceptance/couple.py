# closed forms for one guess: chance that guess and true token agree, for pairs of distributions over the same candidates
import numpy as np, struct
def nucleus(l,k=20,cut=.95,T=1.):
    l=np.asarray(l[:k],float)/T; p=np.exp(l-l[0]); s=p.sum(); c=np.cumsum(p)-p; p=np.where(c<cut*s,p,0); return p/p.sum()
def join(ti,tp,gi,gp):
    ids=np.union1d(ti[tp>0],gi[gp>0]); p=np.zeros(len(ids)); q=np.zeros(len(ids)); p[np.searchsorted(ids,ti[tp>0])]=tp[tp>0]; q[np.searchsorted(ids,gi[gp>0])]=gp[gp>0]; return ids,p,q
def gumbel(p,q):  # sum over x of 1 / sum_y max(p_y/p_x, q_y/q_x)
    a=(p>0)&(q>0); 
    if not a.any(): return np.zeros(len(p))
    P=p[None,:]/np.where(p>0,p,1)[:,None]; Q=q[None,:]/np.where(q>0,q,1)[:,None]; return np.where(a,1/np.maximum(P,Q).sum(1),0)
def loadgum(f):
    b=open(f,'rb').read(); i=0; G={}; out=[]; dt=np.dtype([('l','<f4'),('i','<i4')])
    while i<len(b):
        k=struct.unpack_from('<i',b,i)[0]
        if k==1:
            _,at,n=struct.unpack_from('<3i',b,i); i+=12; a=np.frombuffer(b,dt,n,i); i+=8*n
            if at==0: G={}
            G[at]=a
        else:
            _,at,g,k=struct.unpack_from('<4i',b,i); i+=16; a=np.frombuffer(b,dt,20,i); i+=160
            if at in G: out.append((at,G[at],a))
    return out
