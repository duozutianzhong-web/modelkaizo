# second way: every guess right with the same chance p, best length by trying all; closed form, no sampling
from model import *
def lam(pc,p,F=F0,dm=101.,df=None,c=None,s=None,N=64):
    B,c0,s0,d0=pc; c=c0 if c is None else c; s=s0 if s is None else s; d=dm/B+(d0 if df is None else df)
    return min(((F+U(n))/B+c*n+s+d*(n-1))/((1-p**n)/(1-p)) for n in range(1,N))
if __name__!="__main__": PC_={}
else: PC_=PC
print('p:',.45,.6,.7,.78,.85,.9,.95)
for n,pc in PC.items():
    B,c,s,d=pc; best=dict(F=F0-120,dm=10,df=.4,c=.7*c,s=.6*s)
    print(f'{n:32s} now',*(round(1000/lam(pc,p)) for p in (.45,.6,.7,.78,.85,.9,.95)),'| levers',*(round(1000/lam(pc,p,**best)) for p in (.45,.6,.7,.78,.85,.9,.95)),'| p needed for 100: now %s, levers %s'%tuple(next((round(p,2) for p in np.arange(.3,.995,.01) if 1000/lam(pc,p,**o)>=100),None) for o in ({},best)))
print('GB/s needed for 100 tok/s with all levers, c as DDR5-8000:',{p:next(B for B in range(20,600) if 1000/lam((B,1.,1.5,.6),p,F=F0-120,dm=10,df=.4,c=.7,s=.9)>=100) for p in (.45,.6,.7,.78,.85,.9,.95,.98)})
# several replies at once: n chats, one token each per pass
for n,pc in PC_.items(): B,c,s,d=pc; print(f'{n:32s} together, 4/8/16 replies:',*(round(m/((F0+U(1)*m**.75)/B+c*m+s)*1000) for m in (4,8,16)))
# coarse version of the model as drafter: dense at b bits (now 7.3 on average), experts at b bits, itself drafted by the look-ahead block
W=2300+1007
print('coarse self-drafter, DDR5-5600 and DDR5-8000, text (look-ahead .58), all levers otherwise: tok/s for bits x right share')
for nm in ('DDR5-5600 2ch, 8c VNNI','DDR5-8000 2ch, Arrow Lake'):
    pc=PC[nm]; B,c,s,_=pc; dg=10/B+.4; base=lam(pc,.58,F=F0-120,dm=10,df=.4,c=.7*c,s=.6*s); out=[]
    for bits in (1,2,3):
        for p2 in (.8,.9,.95):
            Fc=2300*bits/8*1.06; xc=min(((Fc+U(n)/415.8*1007*bits/8*1.06)/B+.7*c*n+.6*s+dg*(n-1))/((1-.58**n)/.42) for n in range(1,9))
            t=min(((F0-120+U(m))/B+.7*c*m+.6*s+xc*(m-1))/((1-p2**m)/(1-p2)) for m in range(1,33)); out.append(f'{bits}b/{p2}: {1000/t:.0f}')
    print(nm,'direct',round(1000/base),'|',*out)
