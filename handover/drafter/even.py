from speed import *
import sys
for title,f,p in (('today',75,11),('fixed part halved',37,11)):
    for nm,m in (('text',.58),('code',.776)):
        t0=speed(m,f,p,4.3,N=40000)[1]
        for d in (2.5,1.0):
            lo,hi=m-.25,m
            for _ in range(9): x=(lo+hi)/2; lo,hi=(x,hi) if speed(x,f,p,d,N=40000)[1]>t0 else (lo,x)
            print(title,nm,'%.1f ms per guess breaks even at match %.3f instead of %.3f'%(d,hi,m))
        for add in (.025,.05): print('   ',nm,'+%.3f: %.1f%% faster'%(add,100*(t0/speed(m+add,f,p,4.3,N=40000)[1]-1)))
        print('   ',nm,'2.5 ms per guess: %.1f%%, 1 ms: %.1f%% faster'%tuple(100*(t0/speed(m,f,p,d,N=40000)[1]-1) for d in (2.5,1)))
