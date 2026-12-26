# earlier recording t1 (one token kept per pass, 8 guesses each): the same true distribution met by guesses of depth 1..8.
# depth d at position i uses the block's own streams for d-1 steps; only chains whose earlier guesses were right count
import sys; sys.path.insert(0,sys.path[0]); from couple import *
b=open(sys.argv[1],'rb').read(); dt=np.dtype([('l','f4'),('i','i4')]); o=0; R=[]; D=8
while o+4<=len(b):
    try:
        r={'tok':struct.unpack_from('i',b,o)[0],'g':[]}; o+=4
        for d in range(D): k,p,ms=struct.unpack_from('iff',b,o); o+=12; r['g'].append((k,p,ms,np.frombuffer(b,dt,20,o))); o+=160
        r['top']=np.frombuffer(b,dt,20,o); o+=176; L,=struct.unpack_from('i',b,o); o+=4+D*8+(D+1)*L*8
        if o>len(b): break
        R.append(r)
    except Exception: break
N=len(R); tok=[r['tok'] for r in R]; print(N,'positions'); pair={}
for i in range(N-D-1):
    for d in range(D):
        if any(R[i]['g'][e][0]!=tok[i+1+e] for e in range(d)): break
        t=R[i+d]['top']; g=R[i]['g'][d][3]; ids,p,q=join(t['i'],nucleus(t['l']),g['i'],nucleus(g['l'])); a=np.minimum(p,q).sum(),gumbel(p,q).sum()
        g1=R[i+d]['g'][0][3]; ids,p1,q1=join(t['i'],nucleus(t['l']),g1['i'],nucleus(g1['l'])); pair.setdefault(d+1,[]).append(a+(np.minimum(p1,q1).sum(),gumbel(p1,q1).sum()))
print('depth  n   overlap, shared noise | fresh true streams at the same place: overlap, shared noise | difference +- standard error')
for d,v in pair.items(): v=np.array(v); e=v[:,2]-v[:,0]; print(d,len(v),'  %.3f %.3f | %.3f %.3f | %+.3f +- %.3f'%(*v.mean(0),e.mean(),e.std()/len(e)**.5))
