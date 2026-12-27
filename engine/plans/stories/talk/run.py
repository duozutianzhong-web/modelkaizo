#!/usr/bin/env python3
"""A long talk about a story, with the real model: run.py PROGRAM MODEL FOLDER FROM TO SEED

Sends the questions FROM..TO (1 to 9) of a talk that lives in FOLDER: c conversations, v notes, N.txt and N.think what was answered to
question N. Questions 1 to 6 are the same for every comparison: run them once, copy FOLDER for each seed and program, and go on with 7 to 9.
Options: --ram 5, notes on, no web search, max_tokens 3000 (5000 from question 7 on, as a plan is counted, too), the program's own temperature (None: tools.py sends 0 else), thinking off, seed 100 * SEED + N - 1."""
import json, os, re, sys, time
here = os.path.dirname(os.path.abspath(__file__)); sys.path[:0] = [os.path.join(here, '../../../tests')]; import tools; from tools import Server
real = tools.urllib.request.urlopen; tools.urllib.request.urlopen = lambda *a, **k: real(*a, **{**k, 'timeout': 3000})  # reading takes minutes
Q = ['「灯守隊」という作品のIFストーリーを書いて。灯守隊は影喰いという怪物を青い火で狩る組織、夜会は影喰いの組織。もし海運会社の若社長の瀬名廉太（俺）が、灯守隊ではなく、敵の夜会の首領・久世夜光に金を出していたら、という話。天野灯、桐生宗玄、白波蒼介、番頭の志乃、妹の小夜、幹部の鴉も出して。場面は四つ以上、長めに。',
 '人物の話し方と設定を調べ直して、直して。', 'ここまでをノートにまとめて', '続けて', 'なぜ廉太は夜光に金を出しているの？', open(os.path.join(here, 'sheet.txt'), encoding='utf-8').read(),
 'この設定のとおりに、頭から書き直して', '筋が通っていない。どうして廉太が狩人の本部に出入りしたり、証文を持ち歩いたりするの？', 'まだ話がおかしい。人物の立場もばらばらだ']
prog, model, d = sys.argv[1], sys.argv[2], os.path.abspath(sys.argv[3]); a, b, seed = map(int, sys.argv[4:7]); os.makedirs(d + '/v', exist_ok=True)
def kept(n, s=None): return open(d + '/' + n, 'w', encoding='utf-8').write(s) if s is not None else open(d + '/' + n, encoding='utf-8').read() if os.path.exists(d + '/' + n) else ''
with Server(prog, model, d + '/c', '--ram', '5', threads=int(os.environ.get('THREADS', 4))) as s:
    s.me = kept('me') or json.loads(s.ask('POST', '/api/enter', {'code': re.findall(r'#code=(\w+)', s.words())[-1]})[1])['secret']; kept('me', s.me)
    s.ask('POST', '/api/notes', {'path': d + '/v', 'folder': ''}); time.sleep(2)
    for i in range(a - 1, b):
        t = time.time(); r = s.say(kept('id'), Q[i], notes=True, max_tokens=5000 if i > 5 else 3000, temperature=None, seed=seed * 100 + i); kept('id', r.id); kept(f'{i + 1}.txt', r.text); kept(f'{i + 1}.think', r.thought)
        print(i + 1, '%.0f s' % (time.time() - t), r.done['tokens'], 'tokens', repr(r.text[:60]), [(x['change']['action'], x['change']['file']) for x in r.events if x['type'] == 'change'], flush=True)
