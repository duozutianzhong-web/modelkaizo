import zipfile,csv,io,gzip,json,re,subprocess,os,sys,time
os.chdir(sys.argv[1])
def get(u,t=60):
    for i in range(4):
        r=subprocess.run(['curl','-sSL','-m',str(t),u],capture_output=True)
        if r.returncode==0 and len(r.stdout)>500: return r.stdout
        time.sleep(2)
    print('failed',u); return b''
# dialogues
if not os.path.exists('corp/dlg.jsonl'):
    out=open('corp/dlg.jsonl','w'); n={'ja':0,'en':0}
    for l in gzip.open('raw/oasst.gz','rt'):
        t=json.loads(l); m=t['prompt']; g=m.get('lang')
        if g not in n or (g=='en' and n['en']>2500000): continue
        d=[]
        while m:
            d.append((m['role'],m['text'])); r=[x for x in m.get('replies',[]) if not x.get('deleted')]; m=r[0] if r else None
        if len(d)<2: continue
        n[g]+=sum(len(x[1]) for x in d); out.write(json.dumps({'lang':g,'turns':d},ensure_ascii=False)+'\n')
    print(n)
# Japanese books
z=zipfile.ZipFile('raw/idx.zip'); rows=list(csv.DictReader(io.TextIOWrapper(z.open(z.namelist()[0]),'utf-8-sig')))
who={'夏目漱石':900000,'芥川竜之介':500000,'太宰治':600000,'宮沢賢治':300000,'江戸川乱歩':500000,'新美南吉':100000,'寺田寅彦':400000,'柳田国男':300000,'坂口安吾':300000,'中谷宇吉郎':200000,'北大路魯山人':100000}
if not os.path.exists('corp/ja.txt'):
    out=open('corp/ja.txt','w'); left=dict(who)
    for r in rows:
        k=r['姓']+r['名']
        if k not in left or left[k]<=0 or r['作品著作権フラグ']!='なし' or r['人物著作権フラグ']!='なし' or r['文字遣い種別']!='新字新仮名' or not r['テキストファイルURL'].startswith('https://www.aozora.gr.jp/') or r['役割フラグ']!='著者': continue
        b=get(r['テキストファイルURL'])
        try: y=zipfile.ZipFile(io.BytesIO(b)); t=y.read([x for x in y.namelist() if x.endswith('.txt')][0]).decode('cp932','ignore')
        except Exception as e: print(r['作品名'],e); continue
        t=t.replace('\r',''); p=t.split('-------------------------------------------------------'); t=p[0]+p[-1]; t=re.split('\n底本：',t)[0]
        t=re.sub('《[^》]*》|［＃[^］]*］|｜','',t); t=re.sub('\n{3,}','\n\n',t).strip()
        t=t[:180000]; left[k]-=len(t); out.write('\n\n\n'+t)
    print(left)
if not os.path.exists('corp/en.txt'):
    out=open('corp/en.txt','w')
    for i in (11,1661,1342,84,98,345,205,20203,1228,844,1514,2701,3300):
        t=get(f'https://www.gutenberg.org/cache/epub/{i}/pg{i}.txt').decode('utf-8-sig','ignore').replace('\r','')
        a=t.find('*** START'); a=t.find('\n',a); e=t.find('*** END'); t=t[a:e].strip(); t=re.sub(r'(?<!\n)\n(?!\n)',' ',t)
        print(i,len(t)); out.write('\n\n\n'+t[:900000])
if not os.path.exists('corp/code.txt'):
    out=open('corp/code.txt','w'); n=0
    for d,_,f in sorted(os.walk('/usr/lib/python3.12')):
        if 'test' in d or 'idlelib' in d or 'pydoc_data' in d or 'encodings' in d: continue
        for x in sorted(f):
            if x.endswith('.py') and n<4500000: t=open(os.path.join(d,x),errors='ignore').read(); n+=len(t); out.write('\n\n\n# '+os.path.relpath(os.path.join(d,x),'/usr/lib/python3.12')+'\n'+t)
    print(n)
