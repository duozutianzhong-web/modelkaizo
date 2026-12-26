from model import *
import model
L=[('now',{}),('head proof',dict(head=1)),('drafter in cache',dict(dr=1)),('compute 0.7',dict(cp=1)),('drafter trained (-22% misses)',dict(tr=.22)),('all four',dict(head=1,dr=1,cp=1,tr=.22)),('all, drafter halves misses',dict(head=1,dr=1,cp=1,tr=.5))]
def go(k,pc,head=0,dr=0,cp=0,tr=0,**kw):
    B,c,s,d=pc; F=F0-(head and (190 if k[-1]=='0' else 120)); D=better(POOL[k],tr) if tr else POOL[k]
    return run(D,pc,F=F,c=c*(.7 if cp else 1),s=s*(.6 if cp else 1),dmb=10 if dr else 101,dfix=.4 if dr else None,passes=1500,**kw)
if __name__=='__main__':
    for k in ('text1','ja1','code1','code0'):
        print('\n'+k)
        for n,pc in PC.items(): print(f'{n:32s}',*(f'{1000/go(k,pc,**o)[0]:6.0f}' for _,o in L))
    print('\ncopying, 98% / 99.5% right: 15 now, 63'); 
    for n,pc in PC.items(): print(f'{n:32s}',*(f'{1000/copy(pc,m,p):6.0f}' for p in (.98,.995) for m in (15,31,63)))
