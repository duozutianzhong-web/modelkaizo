# prompts of three kinds; whole subjects are held out for the test
import subprocess,random,sys
S='@S@/'; random.seed(5)
ja_s='京都の観光|味噌汁の作り方|江戸時代の町人の暮らし|量子コンピュータ|睡眠の質|円安の影響|灯台守の孫の物語|猫と犬の違い|転職の悩み|地球温暖化|夏目漱石の小説|日本の祭り|子どもの読書|在宅勤務|富士山の登山|古い時計を直す職人|地方の過疎化|健康的な朝食|宇宙探査|俳句の楽しみ方|北海道の冬|電車の中で出会った二人|貯金の始め方|英語の勉強法'.split('|')
ja_f=['{}について、初心者にもわかるように説明してください。','{}をテーマに、短い文章を書いてください。','{}について友人に送る手紙を書いてください。','{}に関して、よくある質問と答えを三つ挙げてください。','{}について、良い点と悪い点を述べてください。']
en_s='the history of tea|sleeping better|a lighthouse keeper|remote work|electric cars|learning to cook|black holes|the French Revolution|training for a marathon|saving money|a lost dog finding home|climate policy|houseplants|jazz music|job interviews|the immune system|a trip to Iceland|board games|bees and pollination|writing clearly|inflation|old libraries|sailing|teaching children to read'.split('|')
en_f=['Explain {} to a beginner.','Write a short story about {}.','Write an email to a friend about {}.','Give three common questions and answers about {}.','What are the pros and cons of {}?']
co_s='reverses a linked list|merges two sorted lists|counts words in a text file|checks balanced brackets|computes prime numbers up to n|parses a CSV line|implements a stack with push and pop|finds the shortest path in a grid|validates an email address|converts Roman numerals|computes a moving average|implements binary search|removes duplicates from a list|formats a date|implements an LRU cache|multiplies two matrices|reads a JSON configuration file|sorts a list with quicksort|retries a failing HTTP request|computes the edit distance|flattens a nested list|draws a text histogram|implements a simple tokenizer|computes a factorial'.split('|')
co_f=['Write a Python function that {} and explain it briefly.','Write a JavaScript function that {}.','Write a C++ function that {} and add a small test.','Write a Python class or function that {}, with type hints and docstrings.','Write a Java method that {}.']
def tok(texts):
    out=[]
    for t in texts: out.append([int(x) for x in subprocess.run([S+'bins/k18','tokenize',S+'small/Qwen3-0.6B-Q8_0.mkp'],input=t.encode(),capture_output=True).stdout.split()])
    return out
rows={'train':[],'test':[]}
for kind,(sub,form) in enumerate(((ja_s,ja_f),(en_s,en_f),(co_s,co_f))):
    for part,ss in (('test',sub[:4]),('train',sub[4:])):
        ps=[(kind,f.format(s)) for s in ss for f in form]; random.shuffle(ps); rows[part].append(ps if part=='train' else ps[:16])
for part in rows:
    mixed=[p for g in zip(*rows[part]) for p in g]; ids=tok([p[1] for p in mixed])
    with open(f'../rec/{part}.ids','w') as f, open(f'../rec/{part}.kind','w') as g:
        for (k,_),i in zip(mixed,ids): f.write(' '.join(map(str,[151644,872,198]+i+[151645,198,151644,77091,198,151667,271,151668,271]))+'\n'); g.write(f'{k}\n')
    print(part,len(mixed),'prompts, longest',max(map(len,ids)))
