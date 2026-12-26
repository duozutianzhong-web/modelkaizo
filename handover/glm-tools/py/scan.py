import sys,os,re,json,collections; sys.path.insert(0,os.path.dirname(os.path.abspath(__file__))); import hdr
R=json.load(open(os.path.join(hdr.D,'repos.json'))); V={}
for r,v in R.items():
    g=collections.defaultdict(list)
    for p,s in v['files']:
        if re.search(r'mmproj|vision/|vision-enc|layers/|projector|imatrix|dflash|dfly|refusal|vocab|control|experts-|shared/|embed',p,re.I): continue
        g[re.sub(r'-\d{5}-of-\d{5}','',p)].append((p,s))
    for k,f in g.items(): V[(r,k)]=sorted(f)
if __name__=='__main__':
    un=lambda r: bool(re.search('uncens|ablit|derisk|cyber|heretic|maya',r,re.I))
    keys=sorted(V,key=lambda k:(not un(k[0]),-(R[k[0]]['downloads'] or 0),k[1]))
    print(len(keys),'variants',sum(len(V[k]) for k in keys),'files')
    if len(sys.argv)>1: json.dump([[k[0],k[1],round(sum(s for _,s in V[k])/1e9,1)] for k in keys],open(os.path.join(hdr.D,'variants.json'),'w')); [print(k[0],k[1],round(sum(s for _,s in V[k])/1e9,1)) for k in keys]
