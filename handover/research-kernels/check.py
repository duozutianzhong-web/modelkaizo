import re,itertools,random
src='/home/user/modelkaizo/engine/src/'; q=open(src+'qmat.cpp').read(); t=open(src+'iq_tables.h').read(); h=open(__file__.replace('check.py','relabel_tables.h')).read()
T={m[0]:[int(x) for x in m[1].split(',')] for m in re.findall(r'(k\w+)\[\d+\] = \{(.*?)\};',h)}
def arr(s,n): return [int(x) for x in re.findall(r'-?\d+',re.search(n+r'(?:\[\d+\])+ = \{(.*?)\};',re.sub(r'//.*','',s),re.S).group(1))]
import glob
alls=''.join(open(f).read() for f in glob.glob(src+'*.h')+glob.glob(src+'*.cpp'))
random.seed(1)
for name,mag,tag in (('kGridIQ3XXS','kMagIQ3XXS','Small'),('kGridIQ3S','kMagIQ3S','Large')):
    grid=arr(t,name); M=arr(alls,mag); assert len(M)==8
    vA=[62+M[i&7] for i in range(64)]; vB=[62+M[T['k'+tag+'Level0'][i&15]] for i in range(64)]; assert T['k'+tag+'Level0']==T['k'+tag+'Level1']
    bad=n=0; N=len(grid); first,second,ren=(T['k'+tag+k] for k in ('First','Second','Renumber'))
    for old in range(N):
        for signs in range(16):
            for junk in range(4):   # the bits a 16-bit shift brings in from the neighbouring byte
                e=ren[old]; A=first[e]; B=second[e&63]^(A&0x88); hi=lambda x:(x>>4)|(junk<<4)
                v=[vB[B&63],vB[hi(B)&63],vA[A&63],vA[hi(A)&63]]
                v=[124-x if signs>>k&1 else x for k,x in enumerate(v)]
                want=[62+(-1 if signs>>k&1 else 1)*M[grid[old]>>(3*k)&7] for k in range(4)]; n+=1; bad+=v!=want
    print(name,'magnitudes',M,'cases',n,'wrong',bad)
L=arr(q,'kLut'); assert len(L)==64; L=[L[16*i:16*i+16] for i in range(4)]
print('luts',L)
x=[v//2+31 for v in L[0]]; print('XXS all even',all(v%2==0 for v in L[0]),'range',min(x),max(x),'two sums of two products',max(x)*127*4)
c2=lambda c:c if c>=8 else 7-c
print('IQ3S = 2c-15 with c = c>=8 ? c : 7-c:',all(L[1][c]==2*c2(c)-15 for c in range(16)),'sixteen products',15*127*16)
