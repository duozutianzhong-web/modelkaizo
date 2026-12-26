import struct,sys,collections
f=open(sys.argv[1],'rb'); r=lambda n:f.read(n); u=lambda c:struct.unpack('<'+c,r(struct.calcsize(c)))[0]
def s(): return r(u('Q')).decode('utf8','replace')
sc='BbHhIif?'
def v(t):
    if t==8: return s()
    if t==9:
        e=u('I'); n=u('Q'); return [v(e) for _ in range(n)]
    return u({10:'Q',11:'q',12:'d'}.get(t) or sc[t])
m,ver,nt,nk=u('I'),u('I'),u('Q'),u('Q')
for _ in range(nk):
    k=s(); x=v(u('I'))
    if k.startswith('split') or 'align' in k or 'arch' in k: print(k,x)
c=collections.Counter()
for _ in range(nt):
    n=s(); ne=[u('Q') for _ in range(u('I'))]; t=u('I'); o=u('Q'); 
    c[t,'exps' in n]+=1
    if len(sys.argv)>2: print(n,ne,t,o)
print(ver,nt,nk,f.tell(),c)
