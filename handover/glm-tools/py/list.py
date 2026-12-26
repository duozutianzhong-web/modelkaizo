import json,re,sys,urllib.request,urllib.parse
def api(u): return json.load(urllib.request.urlopen(urllib.request.Request('https://huggingface.co/api/'+u,headers={'User-Agent':'gguf-header-check'}),timeout=60))
repos={}
for q in ('GLM-5.3-Flash','GLM5.3-Flash','glm-5.3-flash gguf','GLM-5.3 Flash abliterated','GLM-5.3 Flash uncensored','GLM-5.3-Flash heretic','Swift GLM-5.3'):
    for m in api('models?'+urllib.parse.urlencode({'search':q,'filter':'gguf','limit':200})): repos[m['id']]=m
out={}
for r in sorted(repos):
    if not re.search(r'5\.?3.*flash|flash.*5\.?3',r,re.I): continue
    try: t=api(f'models/{r}/tree/main?recursive=true&limit=1000')
    except Exception as e: print(r,'ERR',e); continue
    fs=[(f['path'],f['size']) for f in t if f['path'].endswith('.gguf')]; out[r]=dict(files=fs,downloads=repos[r].get('downloads'),gated=repos[r].get('gated'))
json.dump(out,open('repos.json','w'))
for r,v in sorted(out.items(),key=lambda x:-(x[1]['downloads'] or 0)):
    g={}
    for p,s in v['files']: k=re.sub(r'-\d{5}-of-\d{5}','',p); g.setdefault(k,[0,0]); g[k][0]+=1; g[k][1]+=s
    print(r,v['downloads']); 
    for k,(n,s) in g.items(): print('    ',k,n,round(s/1e9,1))
