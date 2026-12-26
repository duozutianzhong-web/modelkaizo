# Reads the headers of GGUF files on Hugging Face with range requests. The token lists, which are the same bytes everywhere, are
# taken from a file that was read before and only sampled. Caches what it fetched. usage: hdr.fetch(repo, path, size) -> Head
import json,os,struct,sys,urllib.request,urllib.parse,hashlib,time,random
D=os.path.dirname(os.path.dirname(os.path.abspath(__file__))); LOG=os.path.join(D,'bytes.log')
def get(repo,path,a,n,rev='main'):
    k=os.path.join(D,'hdr',hashlib.sha1(f'{repo}/{path}/{a}/{n}'.encode()).hexdigest()[:20])
    if os.path.exists(k): return open(k,'rb').read()
    u=f'https://huggingface.co/{repo}/resolve/{rev}/'+urllib.parse.quote(path)
    for i in range(4):
        try:
            r=urllib.request.urlopen(urllib.request.Request(u,headers={'User-Agent':'gguf-header-check','Range':f'bytes={a}-{a+n-1}'}),timeout=60)
            if r.status!=206: raise RuntimeError(f'status {r.status}')
            b=r.read(n); break
        except Exception as e:
            if i==3: raise
            time.sleep(2+3*i)
    open(k,'wb').write(b); open(LOG,'a').write(f'{len(b)} {repo}/{path}\n'); return b
F={0:'B',1:'b',2:'H',3:'h',4:'I',5:'i',6:'f',7:'?',10:'Q',11:'q',12:'d'}
class Sparse:  # bytes known so far, by position; fetches what is missing
    def __init__(s,repo,path,size): s.repo,s.path,s.size=repo,path,size; s.parts={}; s.skipped=[]
    def need(s,p,n,win):
        for a,b in s.parts.items():
            if a<=p and p+n<=a+len(b): return b,p-a
        # extend a part that ends here, or start a new one
        for a in sorted(s.parts):
            if a<=p<=a+len(s.parts[a]):
                e=a+len(s.parts[a]); m=min(max(win,p+n-e),s.size-e)
                s.parts[a]+=get(s.repo,s.path,e,m); return s.need(p,n,win)
        s.parts[p]=get(s.repo,s.path,p,min(max(win,n),s.size-p)); return s.need(p,n,win)
class Head: pass
REF=None
def ref():
    global REF
    if REF is None:
        b=open(os.path.join(D,'h1.gguf'),'rb').read(); REF={}
        p=24; nt,nk=struct.unpack_from('<QQ',b,8)
        def s(p): n,=struct.unpack_from('<Q',b,p); return b[p+8:p+8+n],p+8+n
        def val(t,p):
            if t==8: return s(p)[1]
            if t==9:
                e,n=struct.unpack_from('<IQ',b,p); p+=12
                if e==8:
                    for _ in range(n): p=s(p)[1]
                    return p
                return p+n*struct.calcsize(F[e])
            return p+struct.calcsize(F[t])
        for _ in range(nk):
            k,p=s(p); t,=struct.unpack_from('<I',b,p); e=val(t,p+4)
            if k.startswith(b'tokenizer.ggml.') and e-p>100000: REF[k.decode()]=b[p+4:e]
            p=e
    return REF
def fetch(repo,path,size,win=65536):
    h=Head(); S=Sparse(repo,path,size); p=0; h.repo,h.path,h.size,h.S=repo,path,size,S; h.kv={}; h.types={}; h.tensors=[]; h.odd=[]
    W=[16384]
    def rd(n):
        nonlocal p; b,o=S.need(p,n,W[0]); p+=n; return b[o:o+n]
    def u(f): return struct.unpack('<'+f,rd(struct.calcsize('<'+f)))[0]
    def st(): return rd(u('Q'))
    if rd(4)!=b'GGUF': raise RuntimeError('not a GGUF')
    h.version=u('I'); h.nt,h.nk=u('Q'),u('Q')
    def val(t,k):
        nonlocal p
        if t==8: return st().decode('utf8','replace')
        if t==9:
            r=ref().get(k)
            if r is not None and r[:12]==rd(12):
                a=p-12; ok=True
                for _ in range(2):   # samples from the middle
                    o=random.Random(len(k)+_).randrange(12,len(r)-1024); ok&=get(repo,path,a+o,1024)==r[o:o+1024]
                if ok: p=a+len(r); S.skipped.append((a,k)); return f'<as known: {len(r)} bytes>'
                h.odd.append(k+' differs from the known list')
            elif r is not None: h.odd.append(k+' has another length')
            if r is not None and not os.environ.get('LONG'): raise RuntimeError('other token list: '+'; '.join(h.odd))
            if r is None: e,n=u('I'),u('Q')
            else: b,o=S.need(p-12,12,W[0]); e,n=struct.unpack('<IQ',b[o:o+12])
            if r is not None or n>50000: W[0]=1<<20
            v=[val(e,'') for _ in range(n)]; W[0]=win; return v if n<400 else (f'<{n} of type {e}>',v)
        return u(F[t])
    for _ in range(h.nk):
        k=st().decode('utf8','replace'); t=u('I'); h.types[k]=t; h.kv[k]=val(t,k)
        if S.skipped: W[0]=win
    W[0]=win
    for _ in range(h.nt):
        n=st().decode(); d=[u('Q') for _ in range(u('I'))]; t=u('I'); o=u('Q'); h.tensors.append((n,d,t,o))
    al=h.kv.get('general.alignment',32); h.data=(p+al-1)//al*al; h.end=p; return h
T={0:('F32',1,4),1:('F16',1,2),2:('Q4_0',32,18),3:('Q4_1',32,20),6:('Q5_0',32,22),7:('Q5_1',32,24),8:('Q8_0',32,34),10:('Q2_K',256,84),11:('Q3_K',256,110),12:('Q4_K',256,144),13:('Q5_K',256,176),14:('Q6_K',256,210),16:('IQ2_XXS',256,66),17:('IQ2_XS',256,74),18:('IQ3_XXS',256,98),19:('IQ1_S',256,48),20:('IQ4_NL',32,18),21:('IQ3_S',256,110),22:('IQ2_S',256,82),23:('IQ4_XS',256,136),24:('I8',1,1),26:('I32',1,4),27:('I64',1,8),29:('IQ1_M',256,56),30:('BF16',1,2),34:('TQ1_0',256,54),35:('TQ2_0',256,66),39:('MXFP4',32,17)}
def nbytes(d,t):
    n=1
    for x in d: n*=x
    return n//T[t][1]*T[t][2] if t in T else None
