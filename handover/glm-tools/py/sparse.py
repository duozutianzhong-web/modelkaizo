# Writes one variant as GGUF files with real metadata, names, shapes, types and sizes, but holes for the weights.
# usage: sparse.py KEY OUTDIR [tokens]; prints the paths
import sys,os,json,struct; sys.path.insert(0,os.path.dirname(os.path.abspath(__file__))); import hdr
S=json.load(open(os.path.join(hdr.D,'survey.json'))); key,out=sys.argv[1:3]; full=True; v=S[key]; ref=hdr.ref()
def s(x): b=x.encode(); return struct.pack('<Q',len(b))+b
def val(t,x,k):
    if t==8: return s(x)
    if t==9:
        if isinstance(x,str):
            if full: return ref[k]
            e=struct.unpack_from('<I',ref[k])[0]
            return struct.pack('<IQ',8,3)+s('a')+s('b')+s('a b') if e==8 else struct.pack('<IQiii',5,3,1,1,1)
        if not x: return struct.pack('<IQ',4,0)
        e=8 if isinstance(x[0],str) else 7 if isinstance(x[0],bool) else 6 if isinstance(x[0],float) else 5
        return struct.pack('<IQ',e,len(x))+b''.join(val(e,y,'') for y in x)
    return struct.pack('<'+hdr.F[t],x)
for i,(p,size) in enumerate(v['files']):
    kv,ty,ts=v['kv'][i],v['types'][i],v['tensors'][i]
    b=b'GGUF'+struct.pack('<IQQ',3,len(ts),len(kv))+b''.join(s(k)+struct.pack('<I',ty[k])+val(ty[k],x,k) for k,x in kv.items())
    for n,d,t,o in ts: b+=s(n)+struct.pack('<I',len(d))+struct.pack(f'<{len(d)}Q',*d)+struct.pack('<IQ',t,o)
    al=kv.get('general.alignment',32); data=(len(b)+al-1)//al*al; f=os.path.join(out,os.path.basename(p))
    with open(f,'wb') as h: h.write(b); h.truncate(data+size-v['data'][i])
    print(f)
