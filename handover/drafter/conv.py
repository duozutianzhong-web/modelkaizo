# raw recording -> compact arrays (hidden states in 8 bits with a scale per number)
import numpy as np,sys,os
R='@S@/drafter/rec/'; name,ids=sys.argv[1:3]
dt=np.dtype([('id','<i4'),('given','<i4'),('aux','<f2',3072),('ids','<i4',32),('lp','<f4',32)])
b=np.memmap(R+name+'.raw',np.uint8,'r'); kind=[int(x) for x in open(R+ids+'.kind')]; o=0; P=[]; C=[]
while o<len(b):
    p,n=np.frombuffer(b[o:o+8],'<i4'); o+=8; P.append(np.frombuffer(b[o:o+n*dt.itemsize],dt)); C.append((p,kind[p],n)); o+=n*dt.itemsize
if not os.path.exists(R+'scale.npy'):
    x=np.concatenate([p['aux'][1:] for p in P[:16]]).astype(np.float32); np.save(R+'scale.npy',np.minimum(np.abs(x).max(0),12*x.std(0))/127)
s=np.load(R+'scale.npy'); q=[np.clip(np.rint(p['aux'].astype(np.float32)/s),-127,127).astype(np.int8) for p in P]
err=np.concatenate([(a*s-p['aux'].astype(np.float32))[1:].ravel()[::97] for a,p in zip(q[:8],P[:8])]); ref=np.concatenate([p['aux'][1:].astype(np.float32).ravel()[::97] for p in P[:8]])
np.savez(R+name+'.npz',aux=np.concatenate(q),tok=np.concatenate([p['id'] for p in P]),given=np.concatenate([p['given'] for p in P]).astype(np.int8),ids=np.concatenate([p['ids'] for p in P]),lp=np.concatenate([p['lp'] for p in P]).astype(np.float16),conv=np.array(C,np.int32))
print(name,len(P),'conversations',sum(len(p) for p in P),'tokens; error of 8 bits / size %.4f'%(err.std()/ref.std()))
