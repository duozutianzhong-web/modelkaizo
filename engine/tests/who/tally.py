# tally.py SET VERSION: per kind: passages (each owner counts one), right, under a wrong name, missing, seen without any name, under a heading that is no name; requests whose names were not recognised
import json,re,sys
import os; W=os.environ['WHO']+'/'
def blocks(r):
    r=r.split('\n\n(')[0] if not r.startswith('=====') else r
    return [(m[1],m[2]) for m in re.finditer(r'^===== (?!/)(.+?) =====\n(.*?)\n===== /\1 =====',r,re.S|re.M)]
def one(c,o):
    b=blocks(o['result']); N=c['names']; t=dict(due=0,right=0,wrong=0,wrong_silent=0,missing=0,bare=0,fact=0,unrec=int(o['listed']!=N),facts_as_names=int(any(x not in N for x in o['listed'])),noblock=int(not b),bad=0); w=[]
    for p in c['pages']:
        for own,text,mk in p['passages']:
            O=[] if own=='-' else own.split('&'); heads=[h for h,x in b if mk in x]
            for h in heads:
                if h not in N: t['fact']+=1; w.append((mk,'under heading that is no name: '+h))
                elif h not in O: t['wrong']+=1; t['wrong_silent']+=int(not any(n in text for n in O) and own!='-' or own=='-' and False); w.append((mk,f'{own} under {h}'))
            for x in O:
                t['due']+=1
                if x in heads: t['right']+=1
                elif not b and mk in o['result']: t['bare']+=1
                elif not any(h not in N for h in heads): t['missing']+=1; w.append((mk,'missing for '+x))
    t['bad']=int(bool(w) or not b); return t,w
if __name__=='__main__':
    S={c['id']:c for c in json.load(open(W+sys.argv[1]+'.json'))}; R=json.load(open(W+f'out-{sys.argv[2]}-{sys.argv[1]}.json')); K={}
    for o in R:
        c=S[o['id']]; t,w=one(c,o)
        for k in (c['kind'],'SUM'): d=K.setdefault(k,{}); d['req']=d.get('req',0)+1; [d.__setitem__(x,d.get(x,0)+y) for x,y in t.items()]
    s=K.pop('SUM'); K['SUM']=s
    print(sys.argv[1],sys.argv[2]); [print(f'{k:20}',d) for k,d in K.items()]
