import sys,os,json,re; sys.path.insert(0,os.path.dirname(os.path.abspath(__file__))); import hdr
for r,p,s in [('ggml-org/GLM-5.3-Flash-GGUF','mtp-GLM-5.3-Flash-Q4_0.gguf',4947286976),('vultr/GLM-5.3-Flash-GGUF','mtp-GLM-5.3-Flash-Q8_0.gguf',9260112800),('jdziat/GLM-5.3-Flash-QTIP-FLUTE-BITCOS-GGUF','GLM-5.3-Flash-MTP-Q8_0.gguf',9259727872),('neuralll/GLM-5.3-Flash-MTP-GGUF','GLM-5.3-Flash-MTP-Q4_K.gguf',4588592064)]:
    try: h=hdr.fetch(r,p,s)
    except Exception as e: print('ERR',r,p,repr(e)[:300]); continue
    print('==',r,p,h.nt); print({k:(v if len(str(v))<160 else str(v)[:160]) for k,v in h.kv.items() if not k.startswith('tokenizer')})
    for n,d,t,o in h.tensors: print('  ',n,d,hdr.T.get(t,(t,))[0],end=';')
    print()
