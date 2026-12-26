# Final table: candidates at stated distance, bytes per word and speed. cf/ce = r unknown, so each own format is given for several r.
import numpy as np; from speed import run,bits,F0_,E0; import sys; table=sys.modules["table"]; from equal import solve,D,D3E,D3F,TODAY
C=dict(((2,(.0182,.98,.70)),(8,(.0179,.89,.70)),(32,(.0159,.60,.65))))
def kl(f,e,g):
    o=[]
    for r,(fl,c,p) in C.items(): o.append('%.2f'%(fl+c*(g*D(D3E,e)+r*g*D(D3F,f))**p))
    return '/'.join(o)
L=[('today',None,None,None)]
for r in (.25,1,2,8,32):
    for sh in (1.,.9): _,f,e=solve(r,.62,sh); L.append((f'own trellis+feedback, r={r}, error x{sh}',f,e,None))
_,f,e=solve(2,.62,2.); L.append(('same with half the error by GPU training, r=2',f,e,None)); _,f,e=solve(8,.62,2.); L.append(('same, r=8',f,e,None))
L+=[('public trained file at equal wiki distance',6.6,2.9,None),('farther: fixed/2, experts x2/3',3.6,2.2,.62),('all 2.1',2.1,2.1,.62),('all 1.6',1.6,1.6,.62)]
table.SP[16]=5.
first=True
for lab,fb,eb,g in L:
    f,e=(F0_,E0) if fb is None else bits(fb,eb); fb=fb or 7.22; eb=eb or 3.30
    x=run('text1',75.,7.,'avx512',8,f,e,False); y=run('code1',75.,7.,'avx512',8,f,e,False); X=run('text1',75.,7.,'avx512',8,f,e,True); Y=run('code1',75.,7.,'avx512',8,f,e,True)
    if first: print('fields',list(x)); first=False
    ram=lambda z:(f+z['size']*1.007e9*eb/8e6)/z['kept']
    a2=run('text1',75.,7.,'avx2',8,f,e,True)['tps'],run('code1',75.,7.,'avx2',8,f,e,True)['tps']; hi=run('text1',108.,14.,'avx512',16,f,e,True)['tps'],run('code1',108.,14.,'avx512',16,f,e,True)['tps']
    print(f'{lab:46s} {fb:.2f}/{eb:.2f} b, {f:5.0f} MB + {e:.2f} MB/expert, RAM/word {ram(X):5.0f} text {ram(Y):5.0f} code | now {x["tps"]:3.0f}/{y["tps"]:3.0f}, all pieces {X["tps"]:3.0f}/{Y["tps"]:3.0f}, AVX2 {a2[0]:3.0f}/{a2[1]:3.0f}, 16 cores DDR5-8000 SSD14 {hi[0]:3.0f}/{hi[1]:3.0f}'+(f' | predicted KL r=2/8/32: {kl(fb,eb,g)}' if g else ''),flush=True)
