import json,subprocess,glob
E='wt-wait/build/modelkaizo'; M='models/model.mkp'
sp={a['content']:a['id'] for a in json.load(open('../yard/meta/tokenizer.json'))['added_tokens']}; S,X,T,U=(sp[k] for k in('<|im_start|>','<|im_end|>','<think>','</think>'))
def tok(s): return [int(x) for x in subprocess.run([E,'tokenize',M],input=s.encode(),capture_output=True,check=True).stdout.split()]
# a question with 10 found passages, Japanese and English by turns, about 450 tokens each
ja=open('work/long.txt').read(); t=[p for p in ja.split('\n\n') if len(p)>40]; P=[]; cur=''
for p in t:
    cur+=p+'\n\n'
    if len(cur)>700: P.append(cur[:900]); cur=''
import os
e=open('wt-merge/engine/RESEARCH.md').read(); en=[e[i:i+1800] for i in range(2000,16000,2600)]
L=[]
for i in range(5):
    if i<len(P): L.append(P[i])
    if i<len(en): L.append(en[i])
q='次の検索結果を使って、それぞれの資料が何について述べているかを順にまとめ、番号を付けて答えてください。\n\n'+'\n\n'.join(f'[{i+1}] https://example.com/{i+1}\n{x}' for i,x in enumerate(L))
ids=[S]+tok('user\n'+q)+[X]+tok('\n')+[S]+tok('assistant\n')+[T,U]+tok('\n\n'); open('ask.ids','w').write(' '.join(map(str,ids))); print(len(L),len(ids))
