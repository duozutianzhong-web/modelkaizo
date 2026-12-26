# Bytes per token of a variant from its real shapes, and the speed they allow. Reading only: no cache hits, no guesses.
import sys,os,json,collections; sys.path.insert(0,os.path.dirname(os.path.abspath(__file__))); import hdr
S=json.load(open(os.path.join(hdr.D,'survey.json')))
for k,v in S.items():
    if 'err' in v or not any(x in k for x in ('huihui-ai/Huihui-GLM-5.3-Flash-abliterated-GGUF|UD-IQ2_XXS','huihui-ai/Huihui-GLM-5.3-Flash-abliterated-GGUF|UD-Q2_K_XL','152E-IQ2_XXS')): continue
    kv={}; [kv.update({a:b for a,b in x.items() if a not in kv}) for x in v['kv']]; ne=kv['glm5-next.expert_count']; ex=collections.Counter(); emb=res=mtp=0
    for h in v['tensors']:
        for n,d,t,o in h:
            b=hdr.nbytes(d,t); l=int(n.split('.')[1]) if n.startswith('blk.') else -1
            if '_exps' in n: ex[l]+=b
            elif n=='token_embd.weight': emb+=b
            elif l==45: mtp+=b
            else: res+=b
    main={l:b for l,b in ex.items() if l<45}; tok=sum(b/ne*8 for b in main.values())
    print(f"{k}\n  experts {sum(main.values())/1e9:.1f} GB in {len(main)} layers, one {min(main.values())/ne/1e6:.2f}-{max(main.values())/ne/1e6:.2f} MB; look-ahead layer experts {ex.get(45,0)/1e9:.2f} other {mtp/1e9:.2f}; always needed {res/1e9:.2f} GB, embedding table {emb/1e9:.2f}; expert bytes per token {tok/1e9:.2f} GB")
    for ssd in (2,5,7): print(f"  SSD {ssd} GB/s:",' '.join(f"hit {h:.0%} {ssd*1e9/(tok*(1-h)):.2f}" for h in (0,.3,.5,.7,.9)),'tokens/s')
    for bw in (40,60,90): print(f"  all in RAM, {bw} GB/s memory: {bw*1e9/(tok+res):.1f} tokens/s;  100 tokens/s needs {100*(tok+res)/1e9:.0f} GB/s")
