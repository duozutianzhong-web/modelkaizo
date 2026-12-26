import numpy as np, sys
S='/tmp/claude-0/s/353313142956/scratchpad/'
def rd(f):
    b=np.fromfile(S+f,dtype=np.int32); i=0; r=[]
    while i<len(b): l,n=b[i],b[i+1]; r.append((l,n,b[i+2:i+2+n*8])); i+=2+n*8+n*256
    return r
T={k:rd(k) for k in ('tr_code.bin','tr_ja.bin','t_code.bin')}
for k,r in T.items():
    ns=[n for l,n,_ in r if l==0]; print(k,len(r),'passes',len(ns),'first ns',ns[:6],'tokens',sum(ns), 'layers',max(l for l,_,_ in r))
def pop(r,by='token'):
    c=np.zeros((41,256))
    for l,n,p in r:
        if by=='token': np.add.at(c[l],p,1)
        else: c[l][np.unique(p)]+=1
    return c
for a in T:
  for b in T:
    c=pop(T[a]).ravel(); order=np.argsort(-c,kind='stable')
    first=[(l,np.unique(p)) for l,n,p in T[b][:41] if n>16]; tot=sum(len(p) for _,p in first)
    out=[]
    for K in (1730,3000,4500,6500):
        have=set(order[:K]); hit=sum((l*256+e) in have for l,p in first for e in p); out.append(f'{K}: {hit/tot:.2f}')
    print(a,'->',b,'prompt needs',tot,out)
