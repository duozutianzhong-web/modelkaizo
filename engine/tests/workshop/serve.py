# The small PC as the server offers it: its settings, runs and what is typed into them, the files of a conversation, whose they are, and what a relay may ask for.
# serve.py PROGRAM TRIAL. TRIAL: modelkaizo_trial, whose small PC (fake.cpp) only pretends to run something; each line of a command is one thing that it does.
# serve.py PROGRAM: with the real one instead, by hand. PROGRAM needs the kernel in it (machine/build.sh); the disk is loaded and made anew, 25 MB.
import http.client, os, re, shutil, subprocess, sys, tempfile, threading, time, traceback
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
from tools import *
program, trial = (x and os.path.abspath(x) for x in (sys.argv[1:3] + [''])[:2]); check = Checks(); here = os.path.dirname(os.path.abspath(__file__))
SCRIPT = json.dumps({'</think>': 'はい。\n', 'はい。\n': '<|im_end|>'}); hexed = lambda s: (s if isinstance(s, bytes) else s.encode()).hex(); quoted = lambda p: '/'.join(map(urllib.request.quote, p.split('/')))

class Shop(Server):  # in a folder of its own, also for the settings
    def __init__(s, program, pack, d, *a, **env): s.at = d; super().__init__(program, pack, os.path.join(d, 'chats'), '--data', d, *a, env=env)
    def owner(s): s.me = json.loads(s.ask('POST', '/api/enter', {'code': re.findall(r'#code=(\w+)', s.words())[-1]})[1])['secret']
    def post(s, path, body, head={}): code, r = s.ask('POST', path, body, head); return code, json.loads(r or b'{}')
    def ready(s):
        s.post('/api/workshop', {'make': True})
        while s.get('/api/status')['workshop'].get('job'): time.sleep(0.02)
    def begin(s, chat, command='', **more):  # a run: the answer, still open
        c = http.client.HTTPConnection('127.0.0.1', s.port, timeout=60); c.request('POST', '/api/run', json.dumps({'chat': chat, 'command': command, **more}), {'X-Secret': s.me, 'Content-Type': 'application/json'}); r = c.getresponse(); r.of = c
        return r
    def run(s, chat, command='', **more):
        r = s.begin(chat, command, **more); return Run([json.loads(x) for x in r]) if r.status == 200 else (r.status, json.loads(r.read())['error'])
    def files(s, chat): return {x['path']: x['size'] for x in s.get(f'/api/chats/{chat}/work')['files']}
    def file(s, chat, path): return s.ask('GET', f'/api/chats/{chat}/work/{quoted(path)}')
    def put(s, chat, path, data=b'x', method='PUT'): return s.ask(method, f'/api/chats/{chat}/work/{quoted(path)}', data if method == 'PUT' else None, {'Content-Type': 'text/plain' if isinstance(data, bytes) else 'application/json'})[0]  # bytes: the file itself; else as the page sends it
class Run:
    def __init__(s, l): s.lines = l; s.o, s.e = (''.join(x.get(k, '') for x in l) for k in 'oe'); s.files = {x['file']['path']: x['file']['size'] for x in l if 'file' in x}; s.gone = [x['gone'] for x in l if 'gone' in x]; s.steps = [x['step'] for x in l if 'step' in x]; s.done = l[-1].get('done')
    def __repr__(s): return repr(s.lines)[:3000]
def until(f, what='nothing happens'):
    t = time.time()
    while not (r := f()):
        if time.time() - t > 20: raise RuntimeError(what)
        time.sleep(0.01)
    return r
def line(r, key):  # reads on to the next one with this
    while x := r.readline():
        if key in (x := json.loads(x)): return x[key]

def settings(pack, d):  # those of the program itself: they are kept, and wrong ones refused
    with Shop(program, pack, d) as s:
        id = s.say(text='x').id; guest = s.me; check(s.ask('GET', '/api/workshop')[0] == s.post('/api/workshop', {'rules': {'net': 'all'}})[0] == 403 and 'own' not in s.get('/api/status')['workshop'], 'somebody else cannot see or change the settings'); s.owner()
        r = s.get('/api/workshop'); check(r['is'] == 'none' and r['rules']['use'] == 'free' and r['rules']['net'] == 'none' and r['agent'] == {'start': 'show', 'tools': {'pc': True, 'web': True, 'notes': True, 'write': False}, 'minutes': 30, 'rounds': 40}, 'the settings at first', r)
        code, r = s.post('/api/workshop', {'rules': {'use': 'ask', 'net': 'some', 'hosts': ['PyPI.org'], 'memory': 512}, 'agent': {'start': 'go', 'tools': {'write': True}, 'minutes': 90}}); check(code == 200 and r['rules']['use'] == 'ask' and r['rules']['hosts'] == ['pypi.org'] and r['agent'] == {'start': 'go', 'tools': {'pc': True, 'web': True, 'notes': True, 'write': True}, 'minutes': 90, 'rounds': 40}, 'are changed', r)
        for what, q in {'memory': {'rules': {'memory': 5}}, 'a host': {'rules': {'hosts': ['127.0.0.1']}}, 'a way to start': {'agent': {'start': 'x'}}, 'minutes': {'agent': {'minutes': 481}}, 'rounds': {'agent': {'rounds': 9}}, 'an addition': {'add': 'nothing'}, 'JSON': b'{'}.items(): c, e = s.post('/api/workshop', q); check(c == 400 and e['error'], 'refused: ' + what, [c, e])
        check(s.ask('POST', '/api/workshop', {'remove': True}, {'Origin': 'http://evil.example'})[0] == s.ask('POST', '/api/workshop', {'remove': True}, {'Sec-Fetch-Site': 'cross-site'})[0] == s.ask('POST', '/api/workshop', {'remove': True}, {'X-Relay': '1'})[0] == 403, 'other sites and an open relay cannot')
        s.end(); s.start(); again = s.get('/api/workshop'); check(again['rules'] == r['rules'] and again['agent'] == r['agent'], 'and they are there after a new start', again)
        id = s.say(text='x').id; r = s.run(id, 'x'); check(r[0] == 400 and '用意されていません' in r[1], 'no run before there is one', r)

def runs(pack, d):
    with Shop(trial, pack, d) as s:
        s.owner(); id = s.say(text='x').id; w = s.get('/api/status')['workshop']; check(w == {'made': False, 'have': [], 'own': True}, 'the state before it is made', w)
        s.post('/api/workshop', {'make': True}); r = s.get('/api/status')['workshop']; c = s.post('/api/workshop', {'cancel': True}); w = s.get('/api/status')['workshop']; time.sleep(.5); check('job' in r and c[0] == 200 and w == s.get('/api/status')['workshop'] == {'made': False, 'have': [], 'own': True}, 'the making can be called off', [r, w])
        s.post('/api/workshop', {'make': True}); w = s.get('/api/status')['workshop']; check(not w['made'] and w['job'] == {'id': 'base', 'done': 0.5, 'now': '用意しています'}, 'while it is made', w); r = s.run(id, 'x'); c = s.post('/api/workshop', {'add': 'cpp'}); check(r[0] == 400 and '用意しているところ' in r[1] and c[0] == 400, 'no run yet, and nothing else is made', [r, c]); until(lambda: s.get('/api/status')['workshop']['made'])
        r = s.run(id, language='cpp', code='x'); check(r[0] == 400 and 'C++' in r[1], 'C++ needs an addition', r); s.post('/api/workshop', {'add': 'cpp'}); w = s.get('/api/status')['workshop']; check(w['made'] and w['job']['id'] == 'cpp', 'while something is added', w); until(lambda: s.get('/api/status')['workshop']['have'] == ['cpp']); r = s.run(id, language='c++', code='x'); check(r.o.startswith('$ g++ ') and 'main.cpp=x\n' in r.o, 'then it goes', r)
        r = s.run(id, f'out {hexed("漢")[:2]}\nerr {hexed("é")[:2]}\nout {hexed("漢")[2:]}\nerr {hexed("é")[2:]}\nout ff\nout {hexed("😀")[:6]}\nexit 3'); check(r.o == '漢\ufffd\ufffd' and r.e == 'é' and r.done['code'] == 3 and not r.done['late'] and not r.done['stopped'] and not r.done['cut'] and r.done['why'] == '' and r.steps == ['running'], 'letters that come in pieces are sent whole', r)
        r = s.run(id, 'out 1b5b33316d00410a'); check(r.o == '\x1b[31m\0A\n', 'signs of the terminal'); check(s.files(id) == {}, 'and nothing is kept of the program')
        r = s.run(id, language='python', code='print(1)'); check(r.o == '$ python3 main.py\nmain.py=print(1)\n' and s.files(id) == {}, 'code by its language, which is not kept', r); r = s.run(id, language='js', files=[{'path': 'a/b.js', 'text': 'x'}]); check(r.o.startswith('$ qjs --std a/b.js\n'), 'or by its file', r)
        for what, q in {'nothing to run': {}, 'an unknown language': {'language': 'cobol', 'code': 'x'}, 'a path out of it': {'command': 'x', 'files': [{'path': '../x', 'text': ''}]}, 'broken base64': {'command': 'x', 'files': [{'path': 'x', 'base64': '!'}]}}.items(): r = s.run(id, **q); check(isinstance(r, tuple) and r[0] == 400 and r[1], 'refused: ' + what, r)

        # Files: what is made is kept, what is gone is removed, what comes along is for one run.
        r = s.run(id, 'write a.txt eins\nwrite 結果/表.csv 1,2\nwrite a:b x\nfill big 17000000'); check(r.files == {'a.txt': 4, '結果/表.csv': 3} == s.files(id) and sorted(r.done['left']) == ['a:b', 'big'], 'what a run makes is kept, as far as it can be', r); check(s.file(id, '結果/表.csv') == (200, b'1,2') and s.file(id, 'b')[0] == 404, 'and can be fetched')
        r = s.run(id, 'cat a.txt\nls\ndelete a.txt\nwrite 結果/表.csv 3', files=[{'path': 'a.txt', 'text': 'zwei'}, {'path': 'c', 'base64': 'AAH/'}]); check(r.o == 'zweia.txt 4\nc 3\n結果/表.csv 3\n' and r.gone == ['a.txt'] and r.files == {'結果/表.csv': 1} == s.files(id), 'files that come along, and one that is deleted', r)
        check(s.put(id, 'x/y z%.bin', bytes(range(256))) == 200 and s.file(id, 'x/y z%.bin')[1] == bytes(range(256)) and s.run(id, 'cat 結果/表.csv\nls').o.endswith('x/y z%.bin 256\n結果/表.csv 1\n'), 'a file put there is there in the next run', s.files(id)); check(s.put(id, 'x/y z%.bin', method='DELETE') == 200 and s.put(id, 'x/y z%.bin', method='DELETE') == 200 and set(s.files(id)) == {'結果/表.csv'}, 'and can be removed')
        whole = bytes(range(256)); check(s.put(id, 'p/text', {'text': '漢字😀\n\0'}) == s.put(id, 'p/leer', {'text': ''}) == s.put(id, 'p/data', {'data': base64.b64encode(whole).decode()}) == 200 and s.file(id, 'p/text')[1] == '漢字😀\n\0'.encode() and s.file(id, 'p/leer') == (200, b'') and s.file(id, 'p/data')[1] == whole, 'as the page sends it, a text or base64', s.files(id))
        had = s.files(id); code = s.put(id, 'q/絵 2.bin', {'from': 'p/data'}); now = s.files(id); check(code == 200 and s.file(id, 'q/絵 2.bin')[1] == whole and {**now, 'p/data': 256} == {**had, 'q/絵 2.bin': 256} and 'p/data' not in now, 'another name, and it is whole', now)
        had = s.files(id); no = {'nothing': {}, 'two at once': {'text': 'x', 'from': 'p/text'}, 'no text': {'text': 5}, 'broken base64': {'data': '!'}, 'a text by itself': 'x', 'one that is not there': {'from': 'p/none'}, 'one from elsewhere': {'from': '../chat.json'}}; e = {k: s.put(id, 'p/leer', q) for k, q in no.items()}; e['a name that cannot be'] = s.put(id, 'con', {'from': 'p/text'}); e['one that is too large'] = s.put(id, 'big', {'data': base64.b64encode(b'x' * 17000000).decode()}); check(all(x in (400, 404) for x in e.values()) and s.files(id) == had and s.file(id, 'p/text')[1] == '漢字😀\n\0'.encode(), 'refused, and all is as it was', [e, s.files(id)])
        check(s.put(id, 'p/text', {'from': 'p/text'}) == 200 and s.file(id, 'p/text')[1] == '漢字😀\n\0'.encode() and s.put(id, 'p/leer', {'from': 'p/text'}) == 200 and s.file(id, 'p/leer')[1] == '漢字😀\n\0'.encode() and s.file(id, 'p/text')[0] == 404, 'its own name, and one that is taken', s.files(id)); [s.put(id, p, method='DELETE') for p in ('p/leer', 'q/絵 2.bin')]
        got = {p: s.ask('PUT', f'/api/chats/{id}/work/{p}', b'x', {'Content-Type': 'text/plain'})[0] for p in ('../x', '..%2Fx', 'a/%2e%2e/b', '%00', 'a%0Ab', 'con', 'a%3Ab', '%', '%zz', '%ff', '/etc/passwd', '結果'.encode().hex() * 20)}; check(all(x in (400, 404) for k, x in got.items() if k != '/etc/passwd') and set(s.files(id)) <= {'結果/表.csv', 'etc/passwd'}, 'paths that lead elsewhere or cannot be', got)
        s.ask('DELETE', f'/api/chats/{id}/work/etc/passwd'); check(s.put(id, 'big', b'x' * 17000000) == 400 and s.ask('POST', f'/api/chats/{id}/work/a', {})[0] in (400, 404) and set(s.files(id)) == {'結果/表.csv'}, 'one that is too large')

        # Typing, stopping, waiting, and connections that break
        r = s.begin(id, 'out 41\nread', run='7'); line(r, 'o'); a = [s.post('/api/run/input', {'chat': id, 'run': '7', 'text': t})[0] for t in ('ein\n', '漢字')]; b = s.post('/api/run/input', {'chat': id, 'run': '8', 'text': 'x'})[0]; c = [s.post('/api/run/input', {'chat': id, **q})[0] for q in ({'end': True}, {'text': 'x'})]; rest = Run([json.loads(x) for x in r]); check(a == [200, 200] and b == 404 and c[0] == 200 and c[1] in (400, 404) and rest.o.replace('><', '') == '<ein\n漢字>end\n', 'typing into a run', [a, b, c, rest])
        check(s.run(id, 'read', input='all', open=False).o == '<all>end\n' and s.run(id, 'far').o == 'near\n', 'input that comes with it; this PC is near'); r = s.begin(id, 'size\nread\nsize', rows=24, columns=80); check(line(r, 'o') == '24x80\n' and s.post('/api/run/size', {'chat': id, 'rows': 30, 'columns': 100})[0] == s.post('/api/run/input', {'chat': id, 'end': True})[0] == 200 and Run([json.loads(x) for x in r]).o == 'end\n30x100\n', 'a terminal and its size')
        r = s.begin(id, 'write kept 1\nout 41\nsleep 60', run=5); line(r, 'o'); t = time.time(); s.post('/api/run/stop', {'chat': id, 'run': 5}); done = line(r, 'done'); check(done['stopped'] and time.time() - t < 3 and 'kept' in s.files(id), 'stopping, and what it had made stays', done)
        r = s.begin(id, 'out 41\nsleep 60', run=1); line(r, 'o'); second = s.begin(id, 'ls', run=2); check(line(second, 'step') == 'waiting', 'a second one waits'); third = s.begin(id, 'ls', run=3); line(third, 'step'); s.post('/api/run/stop', {'chat': id, 'run': 3}); check(line(third, 'done')['stopped'], 'can be stopped meanwhile'); check(s.run(id, 'x', run=2)[0] == 400, 'one number is one run')
        def leave(r): r.close(); r.of.close()  # as a browser does whose page was closed
        t = time.time(); leave(r); done = line(second, 'done'); check(done['code'] == 0 and time.time() - t < 3, 'a connection that breaks ends its run, and the next one begins', done); r = s.begin(id, 'sleep 60'); line(r, 'step'); leave(r); check(s.run(id, 'out 41').o == 'A', 'also when it says nothing')
        r = s.run(id, 'err 41\nhint メモリ'); check(r.e == 'A\nメモリ\n' and r.done['code'] == 0, 'what the small PC itself adds at the end is told, too, and nothing twice', r)
        r = s.run(id, 'write kept2 1\nbreaks'); check(r.done['code'] == -1 and r.done['why'] == 'こわれました' and s.run(id, 'out 41').o == 'A', 'a small PC that breaks is an error message', r)

        # Whose they are
        mine, s.me = s.me, secrets.token_hex(32); r = [s.run(id, 'ls')[0], s.ask('GET', f'/api/chats/{id}/work')[0], s.file(id, 'kept')[0], s.put(id, 'kept', b'2'), s.put(id, 'kept', method='DELETE'), s.post('/api/run/stop', {'chat': id})[0], s.post('/api/agent', {'chat': id, 'do': 'pause'})[0]]; other = s.say(text='x').id; near = s.run(other, 'far').o; s.me = mine
        check(set(r) == {404} and s.file(id, 'kept') == (200, b'1'), 'somebody else gets nothing of it', r); check(near == 'far\n', 'and has neither network nor folders of this PC'); check([s.run(x, 'ls')[0] for x in ('', '1-1', '../x')] == [404] * 3, 'unknown conversations')
        check(s.ask('GET', f'/api/chats/{id}/work', None, {'X-Relay': '1'})[0] == s.ask('POST', '/api/run', {'chat': id, 'command': 'ls'}, {'Origin': 'null'})[0] == s.ask('PUT', f'/api/chats/{id}/work/a', b'x', {'Origin': 'http://evil.example'})[0] == 403, 'other sites and an open relay get nothing, either')
        e = s.post('/api/run/allow', {'chat': id, 'id': 'x', 'yes': True, 'always': True}); check(e == (404, {'error': 'no such question'}), 'a yes that nobody waits for', e)
        e = [s.post('/api/agent', {'chat': id, **q})[0] for q in ({}, {'do': 'x'}, {'do': 'steer'}, {'do': 'steer', 'text': ''}, {'do': 'steer', 'text': 'x'}, {'do': 'pause'})]; check(e == [400] * 5 + [200], 'orders to the agent that are none, or where there is none; a pause does no harm', e)
        check(s.post('/api/run/allow', {'chat': id, 'id': '', 'yes': False}) == (200, {}), 'to be asked again')

        before = s.files(id); s.say(text='y'); code = s.post('/api/place', {})[0]; check(code == 200 and s.files(id) == before != {}, 'they stay when what can be made again is deleted', [before, s.files(id)])

        # On the disk, after a new start, in the plain copy, and when the conversation goes
        quiet(s); folder = next(a for a, _, f in os.walk(s.at + '/chats') if a.endswith(id) and 'work' in f); check(os.path.exists(os.path.join(folder, 'work')) and not odd(tree(s.at + '/chats'), CHATS) and '結果'.encode() not in open(os.path.join(folder, 'work'), 'rb').read(), 'sealed, in one file with a name that is known', tree(s.at + '/chats'))
        before = s.files(id); s.end(); open(os.path.join(folder, 'work.tmp'), 'w').write('x'); s.start(); check(s.files(id) == before != {} and not os.path.exists(os.path.join(folder, 'work.tmp')), 'there after a new start, without remains', before)
        to = os.path.join(s.at, 'plain'); r = subprocess.run([program, 'plain', to, '--dir', s.at + '/chats'], capture_output=True, encoding='utf-8', env=s.env, timeout=60); copy = os.path.join(to, id, 'work', '結果', '表.csv'); check(r.returncode == 0 and os.path.exists(copy) and open(copy, 'rb').read() == s.file(id, '結果/表.csv')[1], 'they are in the plain copy', r)
        s.ready(); r = s.begin(id, 'out 41\nsleep 60'); line(r, 'o'); check(s.ask('DELETE', '/api/chats/' + id)[0] == 200 and line(r, 'done') is not None, 'deleting the conversation ends its run'); until(lambda: not os.path.exists(folder), 'the folder stays'); check(s.ask('GET', f'/api/chats/{id}/work')[0] == 404, 'and its files are gone')
        s.post('/api/workshop', {'remove': True}); check(not s.get('/api/status')['workshop']['made'], 'the small PC can be removed')

def outside(pack, d):
    if not (node := shutil.which('node')): return print('no node: what comes through a relay is not tried')
    with Shop(trial, pack, d) as s:
        link = subprocess.run([trial, 'link'], capture_output=True, encoding='utf-8', env=s.env, timeout=60).stdout.strip(); s.owner(); id = s.say(text='x').id; s.ready()
        r = subprocess.run([node, os.path.join(here, 'far.mjs'), str(s.port), link, s.me, id], capture_output=True, encoding='utf-8', timeout=120); print(r.stdout + r.stderr, end=''); check(r.returncode == 0, 'what comes through a relay')

CODE = ['```python\n', '#fake\nout e38182\n', 'write 表.csv 1,2\n', '```\n\n```python \n', '#fake\n# input()\nout 3f\n', 'read\n', '``` \n\n```python  \n', '#fake\nwrite kept 1\nout 41\n', 'sleep 60\n', '```  \n']  # three programs for fake.cpp
def paged(pack, d):  # the page itself against the server: engine/tests/page tries it against a scripted one
    if not (node := shutil.which('node')): return print('no node: the page is not tried')
    with Shop(trial, pack, d) as s:
        r = subprocess.run([node, os.path.join(here, 'page.js'), re.search(r'http://\S+#code=\w+', s.words())[0]], capture_output=True, encoding='utf-8', timeout=120); print(r.stdout + r.stderr, end=''); check(r.returncode in (0, 77), 'the page with this server')

def real(pack, d):
    with Shop(program, pack, d) as s:
        s.owner(); id = s.say(text='x').id; t = time.time(); s.ready(); w = s.get('/api/status')['workshop']; check(w == {'made': True, 'have': [], 'own': True}, f'made in {time.time() - t:.0f} s, {s.get("/api/workshop")["disk"] / 1e6:.0f} MB', w); t = time.time()
        r = s.run(id, language='python', code='import sys, os\nprint("こんにちは", os.getuid()); print("だめ", file=sys.stderr)\nopen("表.csv", "w").write("1,2"); os.makedirs("a/b"); open("a/b/c.bin", "wb").write(bytes(range(256)))\nsys.exit(3)'); check(r.o == 'こんにちは 1000\n' and r.e == 'だめ\n' and r.done['code'] == 3 and not r.done['why'] and r.files == {'表.csv': 3, 'a/b/c.bin': 256} == s.files(id) and s.file(id, 'a/b/c.bin')[1] == bytes(range(256)), f'Python, and what it made; the first run took {time.time() - t:.1f} s', r)
        r = s.run(id, 'cat 表.csv; echo; wc -c < a/b/c.bin; rm 表.csv; echo x >> a/b/c.bin; ls /work'); check(r.o.split() == ['1,2', '256', 'a'] and r.gone == ['表.csv'] and r.files == {'a/b/c.bin': 258} == s.files(id), f'the next run has them, changes and deletes them; {r.done["seconds"]} s', r)
        for l, code in {'javascript': 'console.log("は" + 6 * 7)', 'c': '#include <stdio.h>\nint main(void) { printf("は%d\\n", 6 * 7); }', 'sh': 'echo は$((6 * 7))'}.items(): r = s.run(id, language=l, code=code); check(r.o == 'は42\n' and r.done['code'] == 0 and not r.files, l, r)
        # Typing, at once and while it waits; output comes before the end
        ask = 'n = input("名前は？ ")\nprint("はい、" + n)\nimport sys; print(repr(sys.stdin.read()))'; r = s.begin(id, language='python', code=ask, run='1'); got = line(r, 'o'); a = s.post('/api/run/input', {'chat': id, 'run': '1', 'text': '花子\n'})[0]; more = line(r, 'o'); b = [s.post('/api/run/input', {'chat': id, 'run': '1', **q})[0] for q in ({'text': 'おわり'}, {'end': True})]; r = Run([json.loads(x) for x in r]); check((got, a, b) == ('名前は？ ', 200, [200, 200]) and more + r.o == "はい、花子\n'おわり'\n" and r.done['code'] == 0, 'typing', [got, more, r])
        r = s.begin(id, language='python', code=ask, run='2'); s.post('/api/run/input', {'chat': id, 'run': '2', 'text': '太郎\n'}); s.post('/api/run/input', {'chat': id, 'run': '2', 'end': True}); r = Run([json.loads(x) for x in r]); check(r.o == "名前は？ はい、太郎\n''\n", 'typed before it asks', r); check(s.run(id, 'cat', input='あ', open=False).o == 'あ', 'input that comes with it and ends there')
        r = s.begin(id, 'stty size; read x; stty size; test -t 1 && echo tty', rows=24, columns=80, run='3'); got = line(r, 'o'); s.post('/api/run/size', {'chat': id, 'run': '3', 'rows': 30, 'columns': 100}); s.post('/api/run/input', {'chat': id, 'run': '3', 'text': '\n'}); r = Run([json.loads(x) for x in r]); check(got == '24 80\r\n' and '30 100\r\n' in r.o and r.o.endswith('tty\r\n'), 'a terminal and its size', [got, r])
        # Its end
        r = s.begin(id, 'echo 1 > kept; echo A; sleep 60', run='4'); line(r, 'o'); t = time.time(); s.post('/api/run/stop', {'chat': id, 'run': '4'}); done = line(r, 'done'); check(done['stopped'] and time.time() - t < 3 and 'kept' in s.files(id), f'stopping, in {time.time() - t:.2f} s', done)
        r = s.begin(id, 'echo A; sleep 60', run='5'); line(r, 'o'); second = s.begin(id, 'echo B', run='6'); check(line(second, 'step') == 'waiting', 'a second one waits'); t = time.time(); r.close(); r.of.close(); done = line(second, 'done'); check(done['code'] == 0 and time.time() - t < 3, 'a connection that breaks ends its run, and the next one begins', done)
        r = s.run(id, language='python', code='x = []\nwhile True: x.append(bytearray(1 << 20)); x[-1][::4096] = b"x" * 256'); check(r.done['code'] and s.run(id, 'echo A').o == 'A\n' and 'メモリ' in r.e, 'one that wants too much memory is told so, and the next one runs', r); s.post('/api/workshop', {'rules': {'seconds': 10}}); r = s.run(id, 'while :; do :; done'); check(r.done['late'] and 9 < r.done['seconds'] < 14, 'its time is over', r)
        r = s.run(id, 'head -c 3000000 /dev/zero | tr "\\0" x'); check(r.done['cut'] and 1000000 <= len(r.o) <= 1 << 20, 'very much output', [len(r.o), r.done])
        # Network and folder: only what is allowed, and never for somebody who is not at home
        web = 'wget -q -T 5 -O - http://dl-cdn.alpinelinux.org/alpine/MIRRORS.txt | head -c 4'; check(s.run(id, web).o == '', 'no network at first'); s.post('/api/workshop', {'rules': {'net': 'some', 'hosts': ['dl-cdn.alpinelinux.org:80']}}); r = s.run(id, web); check(r.o == 'http', 'a host that is allowed', r); r = s.run(id, web.replace('dl-cdn.alpinelinux.org', 'example.com')); check(r.o == '', 'another one is not', r)
        at = os.path.join(d, 'フォルダ'); os.makedirs(at); open(os.path.join(at, 'a.txt'), 'w').write('mine'); c = s.post('/api/workshop', {'rules': {'folder': 'read', 'at': at}})[0]; r = s.run(id, 'cat /folder/a.txt; echo x > /folder/b.txt'); check(c == 200 and r.o == 'mine' and os.listdir(at) == ['a.txt'], 'a folder of this PC, to be read', r)
        mine, s.me = s.me, secrets.token_hex(32); other = s.say(text='x').id; r = s.run(other, 'cat /folder/a.txt; ' + web); s.me = mine; check(r.o == '' and r.done['code'] != -1, 'neither for somebody else', r)
        s.post('/api/workshop', {'rules': {'folder': 'write'}}); s.me = secrets.token_hex(32); other = s.say(text='x').id; r = s.run(other, 'echo far > /folder/a.txt; echo far > /folder/b.txt'); s.me = mine; check(os.listdir(at) == ['a.txt'] and open(os.path.join(at, 'a.txt')).read() == 'mine' and 'PCのフォルダには入っていません' in r.e, 'who cannot write there, either', r); s.post('/api/workshop', {'rules': {'net': 'none', 'folder': 'none'}})
        s.post('/api/workshop', {'reset': True}); check(s.run(id, 'echo A').o == 'A\n', 'after a reset'); s.end(); s.start(); check(s.run(id, 'cat kept').o == '1\n', 'after a new start'); r = s.begin(id, 'echo A; sleep 60'); line(r, 'o'); check(s.ask('DELETE', '/api/chats/' + id)[0] == 200 and line(r, 'done') is not None, 'deleting the conversation ends its run')
        id = s.say(text='x').id; r = s.post('/api/workshop', {'remove': True}); check(not s.get('/api/status')['workshop']['made'] and s.run(id, 'echo A')[0] == 400, 'removed', r)

with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as d:
    pack, codes = make(program, d, 'talks', 'qwen4exp', SCRIPT), make(program, d, 'codes', 'qwen4exp', json.dumps(dict(zip(('</think>', *CODE), (*CODE, '<|im_end|>')))))
    def part(what, f, *a):
        try: f(*a)
        except Exception as e: check(False, what, [repr(e), [x.lineno for x in traceback.extract_tb(e.__traceback__)]])
    for _ in at_once([lambda f=f, p=p: part(f.__name__, f, p, os.path.join(d, f.__name__)) for f, p in (((settings, pack), (runs, pack), (outside, pack), (paged, codes)) if trial else ((real, pack),))]): pass
sys.exit(check.bad != 0)
