from model import *
import sys
print('F %d MB, first token %d, further tokens %s'%(F0,U(1),[round(U(n)-U(n-1)) for n in range(2,10)]))
c=PC['cloud 4 vCPU (37)']; print('cloud: pass of 1: %.0f ms, of 8: +%.1f per token, of 40: %.0f ms, guess %.1f ms'%(F0/c[0]+U(1)/c[0]+c[1]+c[2],(U(8)-U(1))/7/c[0]+c[1],F0/c[0]+U(40)/c[0]+40*c[1]+c[2],101/c[0]+c[3]))
names={'text1':'text T1 (second prompt)','ja1':'text T1 (hard)','ja0':'text T0 (hard)','code1':'code T1','code0':'code T0'}
for k in names: r=run(POOL[k],c); print('cloud',names[k],'%.1f ms = %.1f tok/s, kept %.2f of %.2f, guesses %.2f'%(r[0],1000/r[0],*r[1:]))
print('cloud 5GB: +13 ms:',*(f"{names[k]} {1000/run(POOL[k],c,ssd=13)[0]:.1f}" for k in names))
print('without guesses:',round(1000/(F0/c[0]+U(1)/c[0]+c[1]+c[2]),1))
