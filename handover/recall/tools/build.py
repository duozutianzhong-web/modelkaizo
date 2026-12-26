# build.py LENGTH_M_TOKENS SEED: writes conv_<L>.txt (records: role, bytes, text) and q_<L>.tsv (split, kind, question, keys...)
import random,sys,json,re,os
os.chdir(os.path.dirname(os.path.abspath(__file__))+'/..')
L=float(sys.argv[1]); R=random.Random(int(sys.argv[2])); want=L*1e6
C={k:open(f'corp/{k}.txt').read() for k in('ja','en','code')}; per={'ja':1.42,'en':4.3,'code':3.6}  # characters per token
held={k:v[-len(v)//50:] for k,v in C.items()}; C={k:v[:-len(v)//50] for k,v in C.items()}
dlg=[json.loads(l) for l in open('corp/dlg.jsonl')]; R.shuffle(dlg)
order=['ja','en','code','dlg']; share={'ja':.40,'en':.30,'code':.18,'dlg':.12}
turns=[]; ask={'ja':['次の文章を読んでおいてください。あとで使います。','資料の続きです。','続きを貼ります。'],'en':['Please read this, I will need it later.','Here is the next part.','More of the text:'],'code':['Here is another file from the project.','次のファイルです。','Please keep this code in mind.']}
ack={'ja':['了解しました。','読みました。','わかりました。続きをどうぞ。'],'en':['Understood.','Got it, I have read it.','Thanks, please go on.'],'code':['I have read the file.','確認しました。','Got it.']}
def cut(t,a,n):
    e=t.find('\n',a+n); e=len(t) if e<0 else e; return t[a:e]
budget={k:want*share[k] for k in order}; pieces=[]
for k in('ja','en','code'):
    t=C[k]; need=int(budget[k]*per[k]); docs=[]; at=R.randrange(len(t)); got=0
    # stretches of 60000 characters from random places, each in several messages
    starts=list(range(0,len(t),60000)); R.shuffle(starts)
    for s in starts:
        if got>=need: break
        a=t.find('\n',s) if s else 0; end=min(len(t),s+60000,a+need-got+1500); block=[]
        while a<end:
            m=cut(t,a,R.choice([700,1500,3000,6000])); a+=len(m)
            if m.strip(): block+=[('u',R.choice(ask[k])+'\n\n'+m.strip()),('a',R.choice(ack[k]))]; got+=len(m)
        pieces.append(block)
got=0
for d in dlg:
    if got>=budget['dlg']: break
    b=[('u' if r=='prompter' else 'a',x) for r,x in d['turns']]
    if len(b)%2: b=b[:-1]
    got+=sum(len(x[1]) for x in b)/4.0; pieces.append(b)
R.shuffle(pieces); turns=[list(x) for p in pieces for x in p]
total=sum(len(x[1])*(.7 if re.search('[ぁ-ん]',x[1][:200]) else .26) for x in turns); tail=len(turns); s=0
while s<max(24000,0.0*total)*1.0 and tail>4: tail-=2; s+=sum(len(x[1])*(.7 if re.search('[ぁ-ん]',x[1][:200]) else .26) for x in turns[tail:tail+2])
ja=lambda s:bool(re.search('[ぁ-んァ-ン]',s)); Q=[]
def place(text,lo,hi):
    # as a message of its own, or in the middle of a longer one
    i=R.randrange(lo,hi)//2*2; how=R.random()
    if how<.5: turns_at.setdefault(i,[]).extend([('u',text),('a',R.choice(['了解しました。','わかりました。覚えておきます。','はい、承知しました。'] if ja(text) else ['Got it.','Noted, thanks for telling me.','All right, I will keep that in mind.']))])
    else:
        t=turns[i][1]; nl=[m.start() for m in re.finditer('\n',t)] or [len(t)]; p=R.choice(nl); turns[i][1]=t[:p]+'\n'+text+t[p:]
turns_at={}
lures={True:['@の件、あとで相談させてください。','@について、友人にも聞いてみました。','@のことは家族にも話してあります。','@については、もう少し考えてから決めます。','さっき@を手帳に書いておきました。','@のことで一つ気になる点があります。'],False:['I talked to a friend about @ yesterday.','I am still not sure about @, let me think.','Please remind me about @ later.','My cousin had an opinion about @, too.','I wrote down some thoughts on @ this morning.','There is one more thing about @ that worries me.']}
for split in('dev','test'):
    facts=[l.rstrip('\n').split('|') for l in open(f'facts/{split}.txt')]; same=[]
    for f in facts:
        place(f[0],0,tail)
        asked=f in facts[:5] or f in facts[-5:]  # ... and asked about before, without an answer
        if asked:
            for _ in range(3): turns_at.setdefault(R.randrange(0,tail)//2*2,[]).extend([('u',f[2][2:]),('a','すみません、わかりません。' if ja(f[2]) else 'Sorry, I do not know.')])
        for q in f[2:]: Q.append((split,'a' if asked and q[0]=='s' else q[0],q[2:],[f[1]])); same+= [(q[2:],f[1])] if q[0]=='s' else []
    for g in(True,False):
        x=[s for s in same if ja(s[0])==g]; R2=random.Random(5); R2.shuffle(x); i=0
        for n in[2]*5+[3]*3:
            y=x[i:i+n]; i+=n; Q.append((split,'m',('それと、' if g else ' And ').join(q for q,_ in y),[k for _,k in y]))
    for l in open(f'facts/series_{split}.txt'):
        st,k1,k2,q1,q2,about=l.rstrip('\n').split('#'); st=st.split('|'); at=sorted(R.sample(range(0,tail//2),len(st)))
        for a,s in zip(at,st): place(s,a*2,a*2+1)
        for y in lures[ja(about)]: place(y.replace('@',about),0,tail)
        Q+=[(split,'f',q1,[k1]),(split,'l',q2,[k2])]
    for i,l in enumerate(open('facts/book.txt')):
        if i%2==(split=='test'):
            x=l.rstrip('\n').split('|'); g,q,k=x[0],x[1],'|'.join(x[2:]); t=next(v for v in(C['ja'] if g=='ja' else C['en'],C['code'],held['ja'],held['en'],held['code']) if k in v); p=t.find(k); a=t.rfind('\n',0,max(0,p-R.randrange(300,2500))); a=max(a,0)
            z=R.randrange(0,tail)//2*2; turns_at.setdefault(z,[]).extend([('u',R.choice(ask['ja' if g=='ja' else 'en'])+'\n\n'+cut(t,a,p-a+R.randrange(300,2500)).strip()),('a','OK')]); Q.append((split,'b',q,[k]))
    for i,l in enumerate(open('facts/recent.txt')):
        if i%2==(split=='test'):
            f,q=l.rstrip('\n').split('|'); z=R.randrange(tail+2,len(turns)-1)//2*2; turns_at.setdefault(z,[]).extend([('u',f),('a','OK')]); Q.append((split,'r',q,[]))
    for l in open(f'facts/none_{split}.txt'): Q.append((split,'n',l.rstrip('\n'),[]))
    for k,p in(('ja','次の文章を要約してください。'),('ja','この文章を英語に翻訳して。'),('en','Summarize this text:'),('en','Translate this into Japanese:'),('code','Explain this code.'),('code','このコードのバグを探して。')):
        t=held[k]
        for n in(500,2500): a=t.find('\n',R.randrange(0,len(t)-9000)); Q.append((split,'p',p+'\n\n'+cut(t,a,n).strip(),[]))
out=[]; mark=None
for i,x in enumerate(turns):
    if i==tail: mark=len(out)
    if i in turns_at and i%2==0: out+=turns_at[i]
    out.append(x)
with open(f'conv_{sys.argv[1]}.txt','wb') as f:
    for i,(r,x) in enumerate(out):
        b=x.encode(); f.write(f"{r}{'m' if i==mark else ' '} {len(b)}\n".encode()+b+b'\n')
with open(f'q_{sys.argv[1]}.tsv','w') as f:
    for s,k,q,ks in Q: f.write('\t'.join([s,k,q.replace('\t',' ').replace('\n','\\n')]+ks)+'\n')
text='\n'.join(x[1] for x in out)
for s,k,q,ks in Q:
    for y in ks:
        if y not in text: print('missing',s,k,y)
print(sys.argv[1],len(out),'messages',len(text),'characters',len(Q),'questions')
