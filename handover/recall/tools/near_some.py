import sys,numpy as np; sys.path.insert(0,sys.argv[1]); import hdr
fn=sys.argv[2]; name=sys.argv[3]; words=sys.argv[4:]
kv,T,e=hdr.parse(fn); al=kv.get('general.alignment',32); base=(e+al-1)//al*al; t=[x for x in T if x[0]==name][0]; print(t[:3])
D,N=t[1]; toks=kv['tokenizer.ggml.tokens']
bs=list(range(33,127))+list(range(161,173))+list(range(174,256)); cs=bs[:]; n=0
for b in range(256):
    if b not in bs: bs.append(b); cs.append(256+n); n+=1
dec={chr(c):b for b,c in zip(bs,cs)}; enc={b:chr(c) for b,c in zip(bs,cs)}
S=lambda i: bytes(dec.get(c,63) for c in toks[i]).decode('utf8','replace')
idx={x:i for i,x in enumerate(toks)}
K=np.array([-127,-104,-83,-65,-49,-35,-22,-10,1,13,25,38,53,69,89,113.],np.float32)
mm=np.memmap(fn,np.uint8,'r',base+t[3])
def rows(a,b):
    if t[2]=='IQ4_NL':
        x=np.asarray(mm[a*(D//32*18):b*(D//32*18)]).reshape(b-a,D//32,18); d=x[:,:,:2].copy().view(np.float16).astype(np.float32); q=x[:,:,2:]; return (np.concatenate([K[q&15],K[q>>4]],2)*d).reshape(b-a,D)
    if t[2]=='Q8_0':
        x=np.asarray(mm[a*(D//32*34):b*(D//32*34)]).reshape(b-a,D//32,34); d=x[:,:,:2].copy().view(np.float16).astype(np.float32); return (x[:,:,2:].view(np.int8)*d).reshape(b-a,D)
    import gguf; from gguf.quants import dequantize; y=gguf.GGMLQuantizationType[{'Q4_K':'Q4_K','Q6_K':'Q6_K','Q4_0':'Q4_0'}[t[2]]]; bs_,ts=gguf.GGML_QUANT_SIZES[y]; rb=D//bs_*ts; return dequantize(np.asarray(mm[a*rb:b*rb]).reshape(b-a,rb),y).reshape(b-a,D)

import re,json,time
words=set(); cjk={S(i):i for i in range(len(toks)) if re.search('[ぁ-んァ-ヶー一-龥]',S(i))}; mx=max(map(len,cjk)); mx=min(mx,8)
for l in open(sys.argv[5]):
    l=l.rstrip('\n')
    for w in re.findall('[A-Za-z]+',l): words|={' '+w,w}
    for r in re.findall('[ぁ-んァ-ヶー一-龥々]+',l):
        p=0
        while p<len(r):
            for n in range(min(mx,len(r)-p),0,-1):
                if r[p:p+n] in cjk: words.add(r[p:p+n]); break
            p+=n
q=[(w,idx.get(''.join(enc[b] for b in w.encode()))) for w in sorted(words)]; q=[x for x in q if x[1] is not None]; print(len(q),flush=True)
t0=time.time(); mean=np.concatenate([rows(i,i+1) for i in range(0,N,97)]).mean(0); ids=[i for _,i in q]; Q=np.concatenate([rows(i,i+1) for i in ids]); out={}; tot=np.zeros(len(q)); sq=np.zeros(len(q))
qs=[Q/np.linalg.norm(Q,axis=1,keepdims=True),Q-mean]; qs[1]/=np.linalg.norm(qs[1],axis=1,keepdims=True); best=[[[] for _ in q] for _ in qs]
for a in range(0,N,8192):
    x=rows(a,min(N,a+8192))
    for v in(0,1):
        y=x-mean*v; y/=np.linalg.norm(y,axis=1,keepdims=True)+1e-9; s=qs[v]@y.T; tot+=s.sum(1)*(v==0); sq+=(s**2).sum(1)*(v==0); p=np.argpartition(-s,24,axis=1)[:,:24]
        for k in range(len(q)): best[v][k]+=[(float(s[k,j]),a+int(j)) for j in p[k]]
for k,(w,i) in enumerate(q): out[w]=[[[S(j),round(v,3)] for v,j in sorted(best[z][k],reverse=True)[1:41]] for z in(0,1)]
m=tot/N; sd=np.sqrt(sq/N-m**2); print('mean',m.mean(),m.min(),m.max(),'sd',sd.mean(),sd.min(),sd.max()); best20=[np.mean([v for _,v in out[w][0][19:20]]) for w,_ in q]; print('20th best',np.percentile(best20,[10,50,90]),'top',np.percentile([out[w][0][0][1] for w,_ in q],[10,50,90]))
json.dump(out,open(sys.argv[4],'w'),ensure_ascii=False); print('seconds',time.time()-t0)
