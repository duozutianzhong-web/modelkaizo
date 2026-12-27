# parts of one answer (same prompt, own heading) and unrelated replies: written by the engine at 5 GB, then recorded word by word
import json,subprocess,re,os,sys
E='wt-wait/build/modelkaizo'; M='models/model.mkp'; Y='yard/meta/tokenizer.json'
sp={a['content']:a['id'] for a in json.load(open(Y))['added_tokens']}; S,X,T,U=(sp[k] for k in('<|im_start|>','<|im_end|>','<think>','</think>'))
def tok(s): return [int(x) for x in subprocess.run([E,'tokenize',M],input=s.encode(),capture_output=True,check=True).stdout.split()]
def chat(q,start): return [S]+tok('user\n'+q)+[X]+tok('\n')+[S]+tok('assistant\n')+[T,U]+tok('\n\n'+start)
sets={}
h=['住まい','食べ物','仕事と商い','娯楽','防火の仕組み','教育と寺子屋','服装','交通と旅']; q='江戸時代の都市の暮らしについて、次の八つの章に分けて、それぞれ詳しく具体的に説明してください：'+'、'.join(h)
sets['sections']=[chat(q,f'## {i+1}. {x}\n\n') for i,x in enumerate(h)]
h=['織田信長','豊臣秀吉','徳川家康','武田信玄','上杉謙信','伊達政宗','明智光秀','石田三成']; q='次の八人の武将の人物像を、生い立ち、性格、主な戦い、功績、最期の順に、それぞれ詳しく紹介してください：'+'、'.join(h)
sets['profiles']=[chat(q,f'## {x}\n\n') for x in h]
h=['class LRUCache','class TTLCache','class LFUCache','def cached(func)','class CacheStats','class DiskCache','class ShardedCache','class TestCaches(unittest.TestCase)']; q='Write a Python module cachekit.py with type hints and docstrings that contains, in this order: '+', '.join(h)+'. Write every part completely.'
sets['code']=[chat(q,f'```python\n{x.replace("(func)","(func: Callable) -> Callable:") if x.startswith("def") else x+":"}\n') for x in h]
sets['unrelated']=[chat(a,'') for a in ('秋の夕暮れを描いた短い物語を書いてください。','Write a Python function that parses an ISO 8601 date without libraries, with tests.','Draft a polite email to a landlord about a broken heating system, with all details.','Prove that there are infinitely many primes, then prove that the square root of 2 is irrational.','肉じゃがの作り方を、材料と手順に分けて詳しく教えてください。','Write a SQL schema and five queries for a library with members, books and loans.','Explain how vaccines work, from the injection to immune memory, for a medical student.','Schreibe einen ausführlichen Reiseführer für drei Tage in Wien.')]
for name,parts in sets.items():
    for i,p in enumerate(parts):
        f=f'{name}-{i}'
        if os.path.exists(f+'.need'): continue
        open(f+'.prompt','w').write(' '.join(map(str,p)))
        r=subprocess.run(['timeout','200',E,'eval',M,'--ids',f+'.prompt','--gen','160','--temp','0','--ram','5'],capture_output=True,env={**os.environ,'MK_ISA':'avx512'}); o=r.stdout.decode(errors='replace'); open(f+'.log','w').write(o); g=[int(x) for x in re.search(r'^gen:(.*)',o,re.M)[1].split()]
        json.dump({'prompt':p,'gen':g},open(f+'.json','w')); open(f+'.all','w').write(' '.join(map(str,p+g)))
        r=subprocess.run(['timeout','200',E,'eval',M,'--ids',f+'.all','--chunk','1','--ram','13'],capture_output=True,env={**os.environ,'MK_ISA':'avx512','MK_REC':f+'.part'}); assert r.returncode==0,r.stderr; os.rename(f+'.part',f+'.need'); a=o[o.rfind('generation:'):]; print(f,len(p),len(g),re.search(r'([\d.]+) tok/s',a)[1],re.search(r'([\d.]+) MB read',a)[1],flush=True)
