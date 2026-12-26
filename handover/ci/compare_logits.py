import sys, numpy as np
M=sys.argv[1]; a,b=np.load(M+'/r32.npy')[:150],np.load(M+'/r64.npy')[:150]; V=a.shape[1]; g={}
for i in ('avx512','avxvnni','avx2','scalar'): g[i]=np.fromfile(f'{M}/lg.{i}',np.float32).reshape(150,-1)
print(a.shape,g['scalar'].shape); at=list(range(0,150,10))+[149]; f=lambda x: ' '.join('%.0e'%v for v in np.abs(x).max(1)[at])
print('size          ',f(b)); print('ref 32 vs 64  ',f(a-b))
for i in g: print(f'{i:8} vs ref',f(g[i]-b),'| vs scalar',f(g[i]-g['scalar']))
