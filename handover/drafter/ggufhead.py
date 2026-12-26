import struct,subprocess,sys,numpy as np,io
U="https://huggingface.co/unsloth/Qwen4-35B-A3B-GGUF/resolve/main/MTP/mtp-Qwen4-35B-A3B-Q4_K.gguf"
def rng(u,a,n):
    return subprocess.run(['curl','-sL','--max-time','60','-r',f'{a}-{a+n-1}',u],capture_output=True).stdout
def parse(f):
    def r(fmt): return struct.unpack('<'+fmt,f.read(struct.calcsize('<'+fmt)))
    def s(): return f.read(r('Q')[0]).decode('utf8','replace')
    f.read(8); nt,nk=r('QQ'); kv={}
    def val(t):
        if t==8: return s()
        if t==9: et,n=r('IQ'); return [val(et) for _ in range(n)]
        return r({0:'B',1:'b',2:'H',3:'h',4:'I',5:'i',6:'f',7:'?',10:'Q',11:'q',12:'d'}[t])[0]
    for _ in range(nk): k=s(); t,=r('I'); kv[k]=val(t)
    T={}
    for _ in range(nt): n=s(); d,=r('I'); sh=r('Q'*d); t,o=r('IQ'); T[n]=(sh,t,o)
    al=kv.get('general.alignment',32); base=(f.tell()+al-1)//al*al; return T,base,kv
if __name__=='__main__':
    head=rng(U,0,24<<20); T,base,kv=parse(io.BytesIO(head)); print(len(T),'tensors; keys',[k for k in kv if 'token' not in k][:40])
    f=open('/home/user/models/qwen4/moe.gguf','rb'); M,mb,_=parse(f)
    for n,(sh,t,o) in T.items():
        if t!=0 or n not in M: 
            if n not in M: print('not in ours:',n,sh,t)
            continue
        c=int(np.prod(sh)); a=np.frombuffer(rng(U,base+o,c*4),np.float32); f.seek(mb+M[n][2]); b=np.frombuffer(f.read(c*4),np.float32)
        print(n,sh,'identical' if np.array_equal(a,b) else 'DIFFERENT, relative difference %.4f'%(np.linalg.norm(a-b)/np.linalg.norm(b)))
