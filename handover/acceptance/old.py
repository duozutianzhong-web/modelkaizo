import sys; sys.path.insert(0,sys.path[0])
import chains; from couple import *
def load(f):  # the earlier helper's recording, as chains from every position
    b=open(f,'rb').read(); dt=np.dtype([('l','f4'),('i','i4')]); o=0; R=[]; D=8
    while o+4<=len(b):
        try:
            r={'tok':struct.unpack_from('i',b,o)[0],'g':[]}; o+=4
            for d in range(D): k,p,ms=struct.unpack_from('iff',b,o); o+=12; r['g'].append((k,np.frombuffer(b,dt,20,o))); o+=160
            o+=176; L,=struct.unpack_from('i',b,o); o+=4+D*8+(D+1)*L*8
            if o>len(b): break
            R.append(r)
        except Exception: break
    return R
def table(R):
    N=len(R)-8; X={k:np.zeros((N,8)) for k in ('share','gum','hit','ent')}
    for i in range(N):
        ok=True
        for d in range(8):
            k,g=R[i]['g'][d]; q=nucleus(g['l']); ok=ok and k==R[i+1+d]['tok']; X['share'][i,d]=q[list(g['i']).index(k)]; X['hit'][i,d]=X['gum'][i,d]=ok; X['ent'][i,d]=-(q[q>0]*np.log(q[q>0])).sum()
    return X
chains.load=load; chains.table=table
