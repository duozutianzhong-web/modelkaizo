# 14 documents of each kind (Japanese, code, English, chat in turns) that no search, test or judgement of this project had seen on 27 December 2026: parts of
# public files not read before. They count once, for the verdict on fixed weights made from the original.
#   python3 -I fresh.py RAW OLD OUT      RAW: folder for the downloads; OLD: folder with calibration.txt and test.txt of engine/make/texts.py
# sha256 of OUT: 4dd23b70b8cc085ceff9370c681e89073a3d32ffd1aaa525b2ec133f9acf8885; every document has more than 400 tokens.
import json,os,random,subprocess,sys,zlib
raw,old,out=sys.argv[1:4]; os.makedirs(raw,exist_ok=True)
C4,STACK=('allenai/c4/resolve/1588ec454efa1a09f29cd18ddd04fe05fc8653a2/multilingual/c4-ja.tfrecord-00500-of-01024.json.gz','allenai/c4/resolve/1588ec454efa1a09f29cd18ddd04fe05fc8653a2/en/c4-train.00500-of-01024.json.gz'),'bigcode/the-stack-smol-xs/resolve/1e3dd39b39787bddb20d7008e4d71c330d99f55b/data/'
for name,path,part in [('ja.gz',C4[0],'0-700000'),('en.gz',C4[1],'0-500000'),('med.json','FreedomIntelligence/medical-o1-reasoning-SFT/resolve/fc2c9e8a37b38f38da6d449564a8c350b244aef4/medical_o1_sft.json','20000000-20400000'),
                       ('limo.jsonl','GAIR/LIMO/resolve/b60f4462da9d927930b9c9bd43399cf875564416/limo.jsonl','9000000-9300000')]+[(l+'.json',STACK+l+'/data.json','') for l in 'php ruby kotlin c-sharp lua'.split()]:
    if not os.path.exists(f'{raw}/{name}'): subprocess.run(['curl','-fsSL','--retry','5','-m','300',*(['-r',part] if part else []),'-o',f'{raw}/{name}','https://huggingface.co/datasets/'+path],check=True); random.seed(20261227); N=14
random.seed(20261227); N=14
rd=lambda n:open(f'{raw}/{n}','rb').read()
def pages(b): return [json.loads(x)['text'] for x in zlib.decompressobj(31).decompress(b).decode('utf8','ignore').split('\n')[:-1]]
def talk(q,think,a): return f'<|im_start|>user\n{q}<|im_end|>\n<|im_start|>assistant\n<think>\n{think}\n</think>\n\n{a}<|im_end|>\n'
ja=[t for t in pages(rd('ja.gz')) if len(t)>900 and sum('\u3041'<=c<='\u3096' for c in t)>.3*len(t)]; en=[t for t in pages(rd('en.gz')) if len(t)>2400]
code={}
for l in 'php ruby kotlin c-sharp lua'.split():
    X=rd(l+'.json').decode('utf8','ignore').split('\n')
    for x in X:
        t=json.loads(x)['content'] if x else ''
        if 2000<len(t)<200*t.count('\n'): code.setdefault(l,[]).append(t[t.rfind('\n',0,random.randrange(max(1,len(t)-3000)))+1:])
for v in code.values(): random.shuffle(v)
src=[v[i] for i in range(9) for v in code.values() if i<len(v)]
med=[]; b=rd('med.json').decode('utf8','ignore'); at=b.index('{',b.index('}'))
while True:
    try: x,at=json.JSONDecoder().raw_decode(b,at); med.append(talk(x['Question'],x['Complex_CoT'],x['Response'])); at=b.index('{',at)
    except ValueError: break
lim=[json.loads(l) for l in rd('limo.jsonl').decode('utf8','ignore').split('\n')[1:-1]]; lim=[talk(x['question'],x['solution'][:2200],'The answer is '+x['answer']) for x in lim]
random.shuffle(ja); random.shuffle(en); random.shuffle(med); random.shuffle(lim); chat=[c for p in zip(med,lim) for c in p]
seen=''.join(open(f'{old}/{n}').read() for n in ('calibration.txt','test.txt')) if old!='-' else ''
K=[]
for k in (ja,src,en,chat):
    k=[t[:3500].replace('\f','') for t in k if t[200:320] not in seen]; print(len(k),end=' '); K.append(k[:N]); assert len(k)>=N
open(out,'w',encoding='utf8').write('\f'.join(k[i] for i in range(N) for k in K)); print('kinds ja code en chat, turn by turn')
