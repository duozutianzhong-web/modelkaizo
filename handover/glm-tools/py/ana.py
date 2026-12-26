import sys,os,re,json,collections; sys.path.insert(0,os.path.dirname(os.path.abspath(__file__))); import hdr
S=json.load(open(os.path.join(hdr.D,'survey.json')))
ref=S['huihui-ai/Huihui-GLM-5.3-Flash-abliterated-GGUF|UD-Q2_K_XL/GLM-5.3-Flash-UD-Q2_K_XL.gguf']; rk={}; [rk.update(x) for x in ref['kv']]; rt={n:tuple(d) for h in ref['tensors'] for n,d,t,o in h}
ENG={0,1,2,6,8,10,11,12,13,14,16,17,18,20,21,22,23,30}
for name,v in S.items():
    if 'err' in v: print('ERR',name,v['err'][:150]); continue
    kv={}; [kv.update(x) for x in v['kv']]; T={n:(tuple(d),t) for h in v['tensors'] for n,d,t,o in h}
    d=[f'{k}={str(kv.get(k,"-"))[:60]}' for k in sorted(set(kv)|set(rk)) if (k.startswith('glm5') or k.startswith('tokenizer.ggml') or 'architecture' in k) and kv.get(k)!=rk.get(k)]
    miss=[n for n in rt if n not in T]; extra=[n for n in T if n not in rt]; shape=[(n,T[n][0],rt[n]) for n in T if n in rt and T[n][0]!=rt[n]]
    ex=collections.Counter(); oth=collections.Counter(); bad=collections.Counter(); eb=ob=0
    for n,(dd,t) in T.items():
        nm=hdr.T.get(t,(str(t),))[0]; b=hdr.nbytes(dd,t) or 0
        if '_exps' in n: ex[nm]+=1; eb+=b
        else: oth[nm]+=1; ob+=b
        if t not in ENG: bad[nm]+=1
    size=sum(s for _,s in v['files'])
    g=lambda l: collections.Counter(re.sub(r'blk\.\d+\.','blk.N.',str(x)) for x in l).most_common(6)
    print(f"== {name} {size/1e9:.1f}GB experts {eb/1e9:.1f} {dict(ex)} other {ob/1e9:.1f} {dict(oth)}"+(f"\n   UNSUPPORTED {dict(bad)}" if bad else ''))
    if d: print('   kv:',' ; '.join(d))
    if miss: print('   missing',len(miss),g(miss))
    if extra: print('   extra',len(extra),g(extra))
    if shape: print('   shapes',len(shape),g(shape)[:4])
