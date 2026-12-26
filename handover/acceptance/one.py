import sys; sys.path.insert(0,sys.path[0]); from couple import *
import sys
for f in sys.argv[1:]:  # files of the older format: gum-ja.bin gum-code.bin
    D=loadgum(f); R={}
    for at,g,t in D:
        tp=nucleus(t['l'])
        for T,cut in ((1,.95),(1,1),(1,.9),(.9,.95),(.8,.95),(.7,.95),(.6,.95),(1.2,.95),(1.2,.9),(.5,1)):
            ids,p,q=join(t['i'][:20],tp,g['i'][:20],nucleus(g['l'],T=T,cut=cut)); R.setdefault((T,cut),[]).append((np.minimum(p,q).sum(),gumbel(p,q).sum()))
        R.setdefault('one',[]).append((tp.max(),tp[list(t['i'][:20]).index(g['i'][0])] if g['i'][0] in t['i'][:20] else 0))
    print(f,len(D))
    for k,v in R.items(): v=np.array(v); print('  ',k,'overlap %.3f  shared noise %.3f'%tuple(v.mean(0)) if k!='one' else 'best true %.3f  best guess %.3f'%tuple(v.mean(0)),' +-%.3f'%(v.std(0)[0]/len(v)**.5))
