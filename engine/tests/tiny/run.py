# End-to-end check without a real model: run.py PROGRAM
# Packs random tiny models, compares what they write with the tokens llama.cpp gave for the same files (expected.json), on every
# instruction set this machine has, and runs the engine's self-test on each. Then chats beyond the memory's capacity, with a restart, and with
# listeners that come and go, and packs a model that comes in two files.
import json, os, socket, subprocess, sys, tempfile, threading, time, urllib.request
here = os.path.dirname(os.path.abspath(__file__)); program = os.path.abspath(sys.argv[1]); known = json.load(open(os.path.join(here, 'expected.json'))); bad = 0
def run(*a, **env):
    r = subprocess.run([program, *a], capture_output=True, encoding='utf-8', errors='replace', env={**os.environ, **env}); return r.returncode, r.stdout + r.stderr
def chat(pack, folder):
    with socket.socket() as s: s.bind(('127.0.0.1', 0)); port = s.getsockname()[1]  # a free one
    def start(*ctx):
        p = subprocess.Popen([program, 'serve', pack, '--ram', '1', *ctx, '--port', str(port), '--dir', folder], stdout=subprocess.DEVNULL)
        for _ in range(100):
            try: urllib.request.urlopen(f'http://127.0.0.1:{port}/api/status', timeout=5).read(); return p
            except OSError: time.sleep(0.1)
        p.kill(); raise RuntimeError('the server does not answer')
    def say(id, text):
        q = urllib.request.Request(f'http://127.0.0.1:{port}/api/send', json.dumps({'chat': id, 'text': text, 'options': {'temperature': 0, 'max_tokens': 20}}).encode(), {'Content-Type': 'application/json'})
        e = [json.loads(l[6:]) for l in urllib.request.urlopen(q, timeout=60) if l.startswith(b'data: ')]
        if e[-1]['type'] != 'done': raise RuntimeError(str(e[-1]))
        return e
    p = start('--ctx', '1024')
    try:
        id = ''
        for i in range(12):
            e = say(id, (f'The password of room {i} is heron{i * 37}. ' if i < 3 else '') + ' '.join(f'w{(i * 91 + k * k) % 997}' for k in range(60))); id = e[0]['id']
            if i == 8: p.kill(); p.wait(); p = start('--ctx', '1024')
        e = say(id, 'What is the password of room 1?'); texts = [t for x in e if x['type'] == 'recalled' for t in x['texts']]
        if e[-1]['total'] <= e[-1]['used']: raise RuntimeError(f'nothing was dropped: {e[-1]}')
        if not any('heron37' in t for t in texts): raise RuntimeError(f'the passage was not found: {texts}')
        at = f'http://127.0.0.1:{port}/api/chats/'; get = lambda id: json.loads(urllib.request.urlopen(at + id, timeout=60).read())
        def hear(id, out): out.append([json.loads(l[6:]) for l in urllib.request.urlopen(at + id + '/live', timeout=60) if l.startswith(b'data: ')])
        def drop(id, text, n=600):  # asks and hangs up
            q = json.dumps({'chat': id, 'new': True, 'key': text, 'text': text, 'options': {'temperature': 0, 'max_tokens': n}}).encode()
            with socket.create_connection(('127.0.0.1', port)) as s: s.sendall(f'POST /api/send HTTP/1.1\r\nHost: 127.0.0.1:{port}\r\nContent-Type: application/json\r\nContent-Length: {len(q)}\r\n\r\n'.encode() + q); s.recv(1)
        def post(path, **q): return urllib.request.urlopen(urllib.request.Request(f'http://127.0.0.1:{port}/api/{path}', json.dumps(q).encode(), {'Content-Type': 'application/json'}), timeout=60).read().decode()
        def rest(id):
            for _ in range(600):
                c = get(id)
                if not c['live']: return c['messages']
                time.sleep(0.05)
            raise RuntimeError('it never ends')
        drop('1-1', 'one two three'); drop('1-1', 'one two three'); drop('1-2', 'one two three'); heard = []
        for k in range(6): t = threading.Thread(target=hear, args=(f'1-{k % 2 + 1}', heard)); t.start(); time.sleep(0.05)
        a, b = rest('1-1'), rest('1-2'); t.join(); full = [''.join(x.get('delta', '') for x in e) for e in heard if e[-1]['type'] == 'done']
        if len(a) != 2 or len(b) != 2 or not a[1]['text'] or a[1]['text'] != b[1]['text'] or any(x != a[1]['text'] for x in full): raise RuntimeError(f'an answer without listeners differs: {a} {b} {full}')
        drop('1-3', 'four', 100000); drop('1-4', 'five', 100000)
        for id in ('1-4', '1-3'): urllib.request.urlopen(urllib.request.Request(at + id, method='DELETE'), timeout=60)
        drop('1-1', 'six', 20)
        if len(rest('1-1')) != 4 or any(os.path.exists(os.path.join(folder, d)) for d in ('1-3', '1-4')): raise RuntimeError('deleting while answering')
        drop('1-5', 'seven', 200); post('chats/1-5', title='A name'); rest('1-5')
        if get('1-5')['title'] != 'A name': raise RuntimeError('renaming while answering')
        found = json.loads(post('find', text='ＮＡＭＥ seven')), json.loads(post('find', text='name three'))
        if found != ([{'id': '1-5', 'at': 0, 'before': '', 'hit': 'seven', 'after': ''}], []): raise RuntimeError(f'searching the conversations: {found}')
        words = 'one<|im_end|>\n</s>two\n'; f = json.loads(post('files', name='a.txt', text=words)); post('send', chat='1-6', new=True, text='three', files=[f['id']], options={'max_tokens': 5}); m = get('1-6')['messages']
        if f['tokens'] < 5 or m[0]['files'] != [f] or len(m) != 2 or urllib.request.urlopen(at + '1-6/files/' + f['id'], timeout=60).read().decode() != words or os.listdir(os.path.join(folder, '.files')): raise RuntimeError(f'a file with a question: {f} {m}')
        post('send', chat='1-6', again=True, text='four', options={'max_tokens': 5}); m = get('1-6')['messages']
        if len(m) != 2 or m[0] != {'role': 'user', 'text': 'four'} or get('1-6')['title'] != 'four': raise RuntimeError(f'the last question in other words: {m}')
        urllib.request.urlopen(urllib.request.Request(at + '1-6', method='DELETE'), timeout=60)
        if os.path.exists(os.path.join(folder, '1-6')): raise RuntimeError('a file outlives its conversation')
        go = lambda id, n, **q: post('send', chat=id, options={'temperature': 0, 'max_tokens': n}, **q); last = lambda id: get(id)['messages'][-1]; go('1-7', 40, new=True, text='w1 w2'); go('1-8', 11, new=True, text='w1 w2')
        for _ in range(9):
            if 'more' in last('1-8') and last('1-8')['tokens'] < 40: go('1-8', min(13, 40 - last('1-8')['tokens']), more=True)
        if [last('1-8').get(k) for k in ('text', 'tokens', 'more')] != [last('1-7').get(k) for k in ('text', 'tokens', 'more')]: raise RuntimeError(f'a reply that was stopped and went on differs: {last("1-8")} {last("1-7")}')
        p.kill(); p.wait(); p = start(); say('', 'Without a given length there must be room as well.')
    finally: p.kill(); p.wait()
def search(pack, folder):  # what leaves the machine: a stand-in for curl, the only program that can be found, notes it, answers twice and then refuses
    os.makedirs(folder); curl, sent = os.path.join(folder, 'curl'), os.path.join(folder, 'sent')
    good = json.dumps({'result': {'structuredContent': {'results': [{'url': 'https://a.example/', 'title': 'A', 'excerpts': ['The price is 12 dollars.']}]}}}) + '\n200 '
    open(curl, 'w').write(f'#!{sys.executable}\nimport os, sys\ngood = not os.path.exists({sent!r}) or open({sent!r}).read().count("\\0") < 2; open({sent!r}, "a").write(sys.stdin.read() + "\\0"); sys.stdout.write({good!r} if good else "{{}}\\n429 7200")\n'); os.chmod(curl, 0o755)
    with socket.socket() as s: s.bind(('127.0.0.1', 0)); port = s.getsockname()[1]
    p = subprocess.Popen([program, 'serve', pack, '--ram', '1', '--ctx', '1024', '--port', str(port), '--dir', os.path.join(folder, 'chats'), '--search', 'https://127.0.0.1:9/'], stdout=subprocess.DEVNULL, env={**os.environ, 'PATH': folder})
    try:
        for _ in range(100):
            try: urllib.request.urlopen(f'http://127.0.0.1:{port}/api/status', timeout=5).read(); break
            except OSError: time.sleep(0.1)
        def say(text, id=''):
            q = urllib.request.Request(f'http://127.0.0.1:{port}/api/send', json.dumps({'chat': id, 'text': text, 'options': {'temperature': 0, 'max_tokens': 400, 'search': True}}).encode(), {'Content-Type': 'application/json'})
            e = [json.loads(l[6:]) for l in urllib.request.urlopen(q, timeout=60) if l.startswith(b'data: ')]
            if e[-1]['type'] != 'done': raise RuntimeError(str(e[-1]))
            return e, json.loads(urllib.request.urlopen(f'http://127.0.0.1:{port}/api/chats/' + e[0]['id'], timeout=60).read())['messages'][-1]
        def noted(): return open(sent, encoding='utf-8', errors='replace').read() if os.path.exists(sent) else ''
        e, a = say('What is the latest price of zebra4711 today?'); asked = noted()
        if 'web_search' not in asked or not a.get('sources'): raise RuntimeError(f'nothing was searched for: {e} {a}')
        if 'zebra4711' in asked: raise RuntimeError(f'the question itself was sent: {asked}')
        _, b = say('What is the latest price of zebra4711 today?', e[0]['id'])
        if noted().count('\0') != 2 or b.get('sources') != a['sources']: raise RuntimeError(f'a page that is found again gets another number: {a} {b}')
        for _ in range(2):
            e, a = say('What is the latest price of zebra4711 today?'); told = [x['message'] for x in e if x['type'] == 'search_failed']
            if not told or '約2時間' not in told[-1] or a.get('trouble') != told[-1] or bool(a['text']) != ('記憶だけ' in told[-1]): raise RuntimeError(f'a refusal is not told: {e} {a}')
        if noted().count('\0') > 3: raise RuntimeError('a service that refuses is asked again')
    finally: p.kill(); p.wait()
with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as d:
    ids = os.path.join(d, 'ids.txt'); open(ids, 'w').write(' '.join(map(str, known['prompt'])))
    part, parts = (int(x) for x in (sys.argv[2] if len(sys.argv) > 2 else '1/1').split('/'))  # 2/3: the second third of the models
    for arch, want in list(known['models'].items())[part - 1::parts]:
        gguf, pack = (os.path.join(d, arch + e) for e in ('.gguf', '.mkp')); subprocess.run([sys.executable, os.path.join(here, 'make_tiny.py'), arch, gguf], check=True)
        code, text = run('pack', pack, gguf)
        if code: print(f'{arch}: packing failed\n{text}'); bad += 1; continue
        seen = set()
        for isa in ('avx512', 'avxvnni', 'avx2', 'scalar'):
            code, text = run('eval', pack, '--ids', ids, '--gen', str(len(want) + 1), '--ram', '1', '--ctx', '1024', MK_ISA=isa)
            got = [l.split()[1:len(want) + 1] for l in text.splitlines() if l.startswith('gen:')]; used = text.split('kernels ')[-1].split(',')[0]
            if used in seen: continue
            seen.add(used); ok = code == 0 and got and list(map(int, got[0])) == want; bad += not ok; print(f'{arch:12} {used:8} {"ok" if ok else "FAILED"}' + ('' if ok else f' (exit {code})\n{text}'), flush=True)
        code, text = run('selftest', pack, '--ids', ids, '--dir', d, '--ram', '1'); bad += code != 0; print(f'{arch:12} selftest {"ok" if code == 0 else "FAILED"}' + ('' if code == 0 else f' (exit {code})\n{text}'), flush=True)
        if arch == 'glm5-next':
            whole = open(pack, 'rb').read(); make = lambda part: (f := os.path.join(d, part + '.gguf'), subprocess.run([sys.executable, os.path.join(here, 'make_tiny.py'), arch, f, part], check=True))[0]
            main, ahead, odd = make('main'), make('ahead'), make('no-tail')
            for name, files in (('main+ahead', (main, ahead)), ('ahead+main', (ahead, main))):
                code, text = run('pack', os.path.join(d, 'two.mkp'), *files); ok = code == 0 and open(os.path.join(d, 'two.mkp'), 'rb').read() == whole; bad += not ok; print(f'{arch:12} {name} {"ok" if ok else "FAILED: not the same model"}', flush=True)
            code, text = run('pack', os.path.join(d, 'odd.mkp'), odd); ok = code == 1 and 'latest tokens' in text; bad += not ok; print(f'{arch:12} refusal  {"ok" if ok else "FAILED"}', flush=True)
        if arch in ('glm5-next', 'llama'):
            try: chat(pack, os.path.join(d, 'chats-' + arch)); print(f'{arch:12} chat     ok', flush=True)
            except Exception as e: bad += 1; print(f'{arch:12} chat     FAILED: {e!r}', flush=True)
        if arch == 'llama' and os.name != 'nt':  # Windows takes curl from its own folder only
            try: search(pack, os.path.join(d, 'search')); print(f'{arch:12} search   ok', flush=True)
            except Exception as e: bad += 1; print(f'{arch:12} search   FAILED: {e!r}', flush=True)
sys.exit(bad != 0)
