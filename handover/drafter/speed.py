# what a better drafter is worth: passes simulated with the engine's own rule for how far to guess
import numpy as np
rng=np.random.default_rng(0)
right=np.array([.13,.20,.29,.54,.52,.78,.68,.91]); right=np.maximum.accumulate(np.array([.13,.20,.29,.52,.54,.68,.78,.91])); w=np.array([47,44,38,42,57,28,27,139.]); w/=w.sum()
def shift(mean):  # moves all confidences on the logit scale until their mean is as wanted
    lo,hi=-6,6; l=np.log(right/(1-right))
    for _ in range(60): m=(lo+hi)/2; lo,hi=(m,hi) if (w/(1+np.exp(-l-m))).sum()<mean else (lo,m)
    return 1/(1+np.exp(-l-m))
def speed(mean,fixed,per,draft,most=14,N=200000):
    c=shift(mean); lam=60.
    for _ in range(12):
        sure=np.ones(N); alive=np.ones(N,bool); n=np.ones(N); cost=np.full(N,float(fixed)); ok=np.ones(N,bool)
        for d in range(most):
            gain=np.zeros(N)
            for ci,wi in zip(c,w): gain+=wi*np.maximum(0,sure*ci*lam-per)
            alive&=gain>draft
            if not alive.any(): break
            k=c[rng.choice(len(c),N,p=w)]; cost+=alive*draft; alive&=sure*k*lam>per; cost+=alive*per; sure=np.where(alive,sure*k,sure); ok&=~alive|(rng.random(N)<k); n+=alive&ok; ok&=alive|ok
        t=cost.sum()/n.sum(); lam=.5*lam+.5*t
    return n.mean(),t
if __name__=='__main__':
    for title,fixed,per in (('12GB now: pass 75 ms + 11 ms per further token',75,11),('if the fixed part were halved',37,11),('if both were halved',37,5.5)):
        print(title)
        for nm,m in (('text 0.58',.58),('text +0.03',.61),('text +0.05',.63),('text +0.10',.68),('code 0.78',.776),('code +0.03',.806),('perfect .97',.97)):
            print('  %-12s'%nm,' | '.join('draft %.1f ms: %.2f tokens, %.1f tok/s'%((d,)+(lambda r:(r[0],1000/r[1]))(speed(m,fixed,per,d))) for d in (4.3,2,1)))
