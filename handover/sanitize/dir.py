import struct,sys,re
def read(p):
    f=open(p,'rb'); h=f.read(24); off,n=struct.unpack('<QQ',h[8:]); f.seek(0,2); size=f.tell(); f.seek(off); b=f.read(n); o=[0]
    def u(fmt):
        s=struct.calcsize(fmt); r=struct.unpack_from(fmt,b,o[0]); o[0]+=s; return r if len(r)>1 else r[0]
    def st(): n=u('<Q'); s=b[o[0]:o[0]+n]; o[0]+=n; return s.decode('utf8','replace')
    d={'trail':size-off-n,'ints':{},'reals':{},'mats':{},'vecs':{},'texts':{}}
    for _ in range(u('<Q')): k=st(); d['ints'][k]=[u('<q') for _ in range(u('<Q'))]
    for _ in range(u('<Q')): k=st(); d['reals'][k]=u('<d')
    d['tokens']=[st() for _ in range(u('<Q'))]; d['merges']=[st() for _ in range(u('<Q'))]
    n=u('<Q'); o[0]+=8*n
    d['pos_after_vocab']=off+o[0]
    for _ in range(u('<Q')): k=st(); d['mats'][k]=u('<IHHiiiIQQ')
    for _ in range(u('<Q')): k=st(); d['vecs'][k]=u('<QQ')
    d['ex']=[]
    for _ in range(u('<Q')): e=u('<Q'); d['ex'].append((e,[u('<IHHiiiIQQ') for _ in range(3)]))
    d['eb']=u('<Q'); d['embed']=u('<IiQQQ'); d['ngram']=u('<IiQQQ'); d['nf']=st(); d['off']=off
    if o[0]<len(b):
        for _ in range(u('<Q')): k=st(); d['texts'][k]=st()
    return d
if __name__=='__main__':
    d=read(sys.argv[1]); print('trail',d['trail'],{k:(v if len(v)<4 else (v[:3],len(v))) for k,v in d['ints'].items()}); print(len(d['tokens']),d['embed'],d['ngram'],d['nf'],{k:v[:40] for k,v in d['texts'].items()})
    seen={}
    for k,m in d['mats'].items(): seen.setdefault(re.sub(r'blk\.\d+','blk.N',k),set()).add((m[0],m[5],m[4]-m[2]))
    for k,v in d['vecs'].items(): seen.setdefault(re.sub(r'blk\.\d+','blk.N',k),set()).add(('v',v[1]))
    for k,v in seen.items(): print(k,sorted(v,key=str)[:6])
    print({tuple((m[0],m[5],m[4]-m[2]) for m in e[1]) for e in d['ex']})
