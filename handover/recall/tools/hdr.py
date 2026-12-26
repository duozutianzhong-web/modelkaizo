import struct,sys,collections,re,json
TY={0:"F32",1:"F16",2:"Q4_0",3:"Q4_1",8:"Q8_0",10:"Q2_K",11:"Q3_K",12:"Q4_K",13:"Q5_K",14:"Q6_K",16:"IQ2_XXS",17:"IQ2_XS",18:"IQ3_XXS",19:"IQ1_S",20:"IQ4_NL",21:"IQ3_S",22:"IQ2_S",23:"IQ4_XS",29:"IQ1_M",30:"BF16"}
def parse(fn):
    b=open(fn,"rb").read(60_000_000); p=[4]
    def rd(f):
        s=struct.calcsize("<"+f); v=struct.unpack_from("<"+f,b,p[0])[0]; p[0]+=s; return v
    def st():
        n=rd("Q"); s=b[p[0]:p[0]+n]; p[0]+=n; return s.decode("utf8","replace")
    F={0:"B",1:"b",2:"H",3:"h",4:"I",5:"i",6:"f",7:"?",10:"Q",11:"q",12:"d"}
    def val(t):
        if t==8: return st()
        if t==9:
            et=rd("I"); n=rd("Q"); return [val(et) for _ in range(n)]
        return rd(F[t])
    v=rd("I"); nt=rd("Q"); nk=rd("Q"); kv={}
    for _ in range(nk):
        k=st(); t=rd("I"); kv[k]=val(t)
    T=[]
    for _ in range(nt):
        n=st(); d=rd("I"); sh=[rd("Q") for _ in range(d)]; ty=rd("I"); off=rd("Q"); T.append((n,sh,TY.get(ty,ty),off))
    return kv,T,p[0]
if __name__=="__main__":
    for fn in sys.argv[1:]:
        kv,T,e=parse(fn); print("=====",fn,"tensors",len(T),"hdr_end",e)
        for k,v in kv.items():
            s=v if not isinstance(v,list) else f"[{len(v)}] {v[:12]}"
            print(" ",k,"=",str(s)[:260])
        c=collections.Counter()
        for n,sh,ty,_ in T:
            q=1
            for s in sh:q*=s
            c[(re.sub(r"blk\.\d+\.","",n),ty)]+=1
        for k,v in sorted(c.items()): print("   ",k,v)
