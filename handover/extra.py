from table import *
from alt import lam
A=dict(head=1,dr=1,cp=1,tr=.22)
for nm in ('DDR5-5600 2ch, 8c VNNI','DDR5-8000 2ch, Arrow Lake'):
    pc=PC[nm]; print(nm)
    for k in ('text1','code1'):
        full=1000/go(k,pc,**A)[0]; print(' ',k,'all four %.0f; without:'%full,{x:round(1000/go(k,pc,**{**A,x:0})[0]) for x in A},'; work per token twice as slow: now %.0f, all %.0f'%tuple(1000/go(k,(pc[0],2*pc[1],2*pc[2],2*pc[3]),**o)[0] for o in ({},A)))
        for ram,mb in ((8,{'text1':75,'code1':115}[k]),(16,{'text1':9,'code1':31}[k])):
            print('   RAM',ram,'now / all at SSD 2, 5, 7, 14 GB/s:',end=' ')
            for ssd in (2,5,7,14):
                r=[]
                for o in ({},A):
                    t=go(k,pc,**o)[0]; io=mb/ssd; w=max(.28*io,io-.7*t); r.append(round(1000/(t+w)))
                print('%d/%d'%tuple(r),end='  ')
            print()
    B,c,s,d=pc
    print('  right share a drafter needs for 100 tok/s, by MB read per guess:',{x:next((round(p,2) for p in np.arange(.5,.996,.01) if 1000/lam(pc,p,F=F0-120,dm=x,df=.4,c=.7*c,s=.6*s)>=100),None) for x in (10,50,100,200,400,800)})
print('every guess right, best of up to 16 a pass, all levers:',{n:round(1000/lam(pc,.99999,F=F0-120,dm=10,df=.4,c=.7*pc[1],s=.6*pc[2],N=17)) for n,pc in PC.items()})
for o in ({},A): print('kept per pass',{(k,n[:9]):tuple(round(x,1) for x in go(k,PC[n],**o)[1:]) for k in ('text1','code1') for n in ('DDR5-5600 2ch, 8c VNNI','DDR5-8000 2ch, Arrow Lake')})
