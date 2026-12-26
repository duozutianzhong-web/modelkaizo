# What a cached header says: settings and kinds of tensors. Usage: look.py TOOL HEADS MODEL...
import importlib.util, sys, re, collections, struct
spec=importlib.util.spec_from_file_location("t",sys.argv[1]); t=importlib.util.module_from_spec(spec); spec.loader.exec_module(t)
class H(t.Header):
    def __init__(s,source):
        s.names=[]; s.infos=[]; super().__init__(source)
        s.at=24; n,p=struct.unpack_from("<QQ",source.data,8)
        for _ in range(p): s.text(); k=s.one("I"); (s.text() if k==8 else s.list() if k==9 else s.one(s.scalar(k)))
        for _ in range(n):
            name=s.text().decode("utf-8","replace"); r=s.one("I"); d=[s.one("Q") for _ in range(r)]; ty=s.one("I"); s.one("Q"); s.infos.append((name,d,ty))
def load(what,cache):
    repo,_,w=what.partition(":"); files,_=t.files_of(repo,w,cache); hs=[]
    for f in files:
        u=f"{t.HUB}/{repo}/resolve/main/{t.urllib.parse.quote(f)}"; d,size,_=t.header_of(u,cache); s=t.Remote(u); s.data,s.size=d,size; hs.append(H(s))
    return files,hs
if __name__=="__main__":
    c=t.Cache(sys.argv[2])
    for m in sys.argv[3:]:
        files,hs=load(m,c); print("=====",m,files[0],len(files))
        for k,v in hs[0].meta.items():
            if not k.startswith(("tokenizer.","general.","quantize","split")) or "architecture" in k: print("  ",k,"=",str(v)[:80])
        pat=collections.OrderedDict()
        for h in hs:
            for n,d,ty in h.infos: pat.setdefault(re.sub(r"\b\d+\b","N",n),[]).append((d,ty))
        for p,l in pat.items(): print("  ",p,len(l),l[0][0],"" if all(x[0]==l[0][0] for x in l) else "…",sorted({x[1] for x in l}))
