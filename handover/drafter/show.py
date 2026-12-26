import sys,numpy as np; sys.path.insert(0,'@S@/drafter/src'); from ggufhead import parse

f=open('/home/user/models/small/Qwen3-0.6B-Q8_0.gguf','rb'); r=parse(f); meta=r[2]
tk=meta['tokenizer.ggml.tokens'] if isinstance(meta,dict) and 'tokenizer.ggml.tokens' in meta else None
if tk is None: print(type(meta), list(meta)[:5] if hasattr(meta,'__iter__') else meta); sys.exit()
bs=list(range(33,127))+list(range(161,173))+list(range(174,256)); cs=bs[:]; n=0
for b in range(256):
    if b not in bs: bs.append(b); cs.append(256+n); n+=1
back={chr(c):b for b,c in zip(bs,cs)}
z=np.load('@S@/drafter/rec/'+sys.argv[1]+'.npz'); o=0
for p,k,m in z['conv'][:int(sys.argv[2])]:
    t=z['tok'][o:o+m]; o+=m; print(p,k,m,b''.join(bytes(back.get(c,32) for c in tk[i]) for i in t).decode('utf8','replace').replace('\n','|')[:400]); print()
