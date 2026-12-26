import sys,os,json; sys.path.insert(0,os.path.dirname(os.path.abspath(__file__))); import hdr
S=json.load(open(os.path.join(hdr.D,'survey.json')))
for n,v in S.items():
    if 'err' in v: print('ERR',n,v['err'][:120]); continue
    a=[k.get('general.architecture') for k in v['kv']]; pre=sorted({x.split('.')[0] for k in v['kv'] for x in k}-{'general','tokenizer','split','quantize'})
    print(a[0] if len(set(a))==1 else a,pre,[k.get('general.name') for k in v['kv']][0],n.split('|')[1])
