import sys,os,re,json,collections; sys.path.insert(0,os.path.dirname(os.path.abspath(__file__))); import hdr,scan
V,R=scan.V,scan.R; by=collections.defaultdict(list)
for k,f in V.items(): by[k[0]].append((sum(s for _,s in f),k[1]))
ALL=('huihui-ai/','SyndicateLabs/','orcarouter/','BoldingBuilds/','axi0mX','peasantsmith','AliceThirty','mrfakename','GCSA-AiLab/GLM-5.3-Flash-Uncensored-RCO-GSQ-GGUF-Original','DmitryDB','antirez','ggml-org','6block','avar6','jdziat')
out=[]; seen=set()
for r in sorted(by,key=lambda r:-(R[r]['downloads'] or 0)):
    if re.search('LAYR|control-vec|LoRA|lora|-layers|cyber-GLP',r) or len(by[r])>40: continue
    if re.search('huihui',r,re.I) and not r.startswith('huihui-ai'): continue
    c=sorted(by[r]); big=[x for x in c if x[0]>20e9]
    if not big: big=c[:1]
    if not r.startswith(ALL): big=big[:1]+[x for x in big if 100e9<x[0]<200e9][:1] if len(big)>1 else big
    for s,p in dict.fromkeys(big):
        key=tuple(sz for _,sz in V[(r,p)])
        if key in seen: continue   # the same sizes: a copy
        seen.add(key); out.append((r,p))
print(len(out)); res={}
for r,p in out:
    try:
        hs=[hdr.fetch(r,q,s) for q,s in V[(r,p)]]; res[r+'|'+p]=dict(kv=[h.kv for h in hs],types=[h.types for h in hs],tensors=[h.tensors for h in hs],data=[h.data for h in hs],files=V[(r,p)]); print('ok ',r,p,len(hs),sum(h.nt for h in hs),flush=True)
    except Exception as e: res[r+'|'+p]=dict(err=repr(e)); print('ERR',r,p,repr(e)[:200],flush=True)
    json.dump(res,open(os.path.join(hdr.D,'survey.json'),'w'))
