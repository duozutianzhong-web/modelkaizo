import sys,os; sys.path.insert(0,os.path.dirname(os.path.abspath(__file__))); import hdr,json,collections
R=json.load(open(os.path.join(hdr.D,'repos.json')))
def one(repo,sub):
    fs=sorted(f for f in R[repo]['files'] if f[0].startswith(sub)); hs=[hdr.fetch(repo,p,s) for p,s in fs]; return hs
if __name__=='__main__':
    hs=one(sys.argv[1],sys.argv[2]); 
    for h in hs:
        print(h.path,h.size,'v',h.version,'nt',h.nt,'nk',h.nk,'data',h.data,h.odd)
        for k,v in h.kv.items(): print('  ',k,h.types[k],'=',str(v)[:150].replace('\n','\\n'))
    c=collections.Counter()
    for h in hs:
        for n,d,t,o in h.tensors: c[hdr.T.get(t,(t,))[0]]+=1
    print(c)
