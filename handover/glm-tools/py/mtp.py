import sys,os,json,re; sys.path.insert(0,os.path.dirname(os.path.abspath(__file__))); import hdr
R=json.load(open(os.path.join(hdr.D,'repos.json')))
it=R.items() if isinstance(R,dict) else [(r['id'],r) for r in R]
n=0
for r,v in it:
    fs=v.get('files') if isinstance(v,dict) else v
    for f in fs:
        p,s=(f['path'],f['size']) if isinstance(f,dict) else f
        if p.endswith('.gguf') and re.search('mtp|nextn|draft|dspark|assistant',p,re.I) and s<20e9: print(r,p,s/1e9)
