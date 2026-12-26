# That every file the program makes lies where it belongs, and goes when nothing needs it any more: files.py PROGRAM [KILLS] [SEED]
# What is allowed in a folder is written down here once more, apart from places.h: whatever else turns up is a fault.
import base64, os, random, re, shutil, sys, tempfile, threading, time
from tools import *
program = os.path.abspath(sys.argv[1]); kills = int(sys.argv[2]) if len(sys.argv) > 2 else 12; seed = int(sys.argv[3]) if len(sys.argv) > 3 else time.time_ns() % 100000; check = Checks()
ID, OWNER, START = '[0-9a-z-]{1,40}', '[0-9a-f]{32}', r'\.start-[0-9a-f]{16}/(state|memory\.(kv|rec))'
CHATS = [rf'{OWNER}/{ID}/(chat\.json|tokens|state-\d+|memory\.(kv|rec)|files/{ID}(\.seen)?)', rf'{OWNER}/(\.rules|\.files/{ID}(\.seen)?|{START})', START, r'\.need\.json']

def tree(d): return sorted(os.path.relpath(os.path.join(a, x), d).replace(os.sep, '/') for a, _, files in os.walk(d) for x in files)
def folders(d): return sorted(os.path.relpath(os.path.join(a, x), d).replace(os.sep, '/') for a, dirs, _ in os.walk(d) for x in dirs)
def odd(names, allowed): return [x for x in names if not any(re.fullmatch(a, x) for a in allowed)]
def quiet(s, within=60):  # until nothing is being read, written or deleted
    t = time.time(); d = s.how[s.how.index('--dir') + 1]
    while s.get('/api/status')['busy'] or os.path.exists(os.path.join(d, '.gone')):
        if time.time() - t > within: raise RuntimeError('still busy')
        time.sleep(0.02)
    time.sleep(0.1)  # what an answer leaves is stored after it
def put(path, data=b'x', hours=0):
    os.makedirs(os.path.dirname(path), exist_ok=True); open(path, 'wb').write(data if isinstance(data, bytes) else data.encode())
    if hours: os.utime(path, (time.time() - hours * 3600,) * 2)
def age(folder, hours):
    for a, dirs, files in os.walk(folder, topdown=False): [os.utime(os.path.join(a, x), (time.time() - hours * 3600,) * 2) for x in dirs + files]
def picture(s, w=64): return json.loads(s.ask('POST', '/api/files', {'kind': 'image', 'name': 'p.png', 'size': 9, 'width': w, 'height': w, 'rgb': base64.b64encode(bytes(w * w * 3)).decode(), 'view': 'data:image/jpeg;base64,AAAA'})[1])['id']
def text(s, x): return json.loads(s.ask('POST', '/api/files', {'name': 'a.txt', 'text': x})[1])['id']
def send(s, id='', text='', files=(), new=False, **options): return Answer(list(s.listen('/api/send', {'chat': id, 'text': text, 'files': list(files), 'new': new, 'options': {'temperature': 0, 'max_tokens': 24, **options}})))
def whole(s, d):  # every folder of a conversation is one, and every file in it belongs to a question
    h = [os.path.join(d, x) for x in os.listdir(d) if re.fullmatch(OWNER, x)]; there = {x for p in h for x in os.listdir(p) if re.fullmatch(ID, x)}; known = {c['id']: s.get('/api/chats/' + c['id']) for c in s.get('/api/chats')}
    files = {i: sorted(f['id'] for m in c['messages'] for f in m.get('files', [])) for i, c in known.items()}; lie = {i: sorted(x for x in os.listdir(os.path.join(p, i, 'files')) if '.' not in x) if os.path.exists(os.path.join(p, i, 'files')) else [] for p in h for i in there if os.path.exists(os.path.join(p, i))}
    return [there, set(known), files, lie] if there != set(known) or files != lie else []

def remains(pack, d):  # what earlier versions, a stop, or a deleted conversation have left
    with Server(program, pack, d, '--ctx', '4096', '--search', 'https://127.0.0.1:1/') as s:
        quiet(s); s.ask('POST', '/api/rules', {'text': 'kurz'}); f = text(s, 'eins zwei drei'); a = send(s, text='hallo', files=[f], search=True); b = send(s, text='noch eine', search=True); quiet(s); waits = text(s, 'wartet'); h = home(d)
        now = tree(d); check(not odd(now, CHATS) and not whole(s, d), 'a program that runs has only what belongs there', odd(now, CHATS) + whole(s, d)); starts = [x for x in now if x.endswith('/state')]; check(len(starts) == 2, 'one beginning for everybody and one with his rules', starts); s.end()
        mine = os.path.join(h, a.id); keep = {}
        def plant(what, *paths):
            for p in paths: put(p); keep[p] = what
        for i in range(4): shutil.copytree(os.path.join(d, os.path.dirname(starts[0] if starts[0][0] == '.' else starts[1])), os.path.join(d, f'.start-{i:016x}')); age(os.path.join(d, f'.start-{i:016x}'), i * 200)
        shutil.copytree(os.path.join(d, os.path.dirname(starts[1] if starts[0][0] == '.' else starts[0])), os.path.join(h, '.start-00000000000000aa')); age(os.path.join(h, '.start-00000000000000aa'), 24 * 40); put(os.path.join(h, '.start-00000000000000bb', 'memory.kv'))
        for p in ('.need.kv', '.need.rec', '.need.json.tmp', '.gone/1-1/chat.json', f'{ "c" * 32 }/5-5/memory.kv', '7-7/memory.kv', '.files/3-3'): put(os.path.join(d, p), hours=50)
        for p in ('.rules.tmp', f'{a.id}/chat.json.tmp', f'{a.id}/state-99.tmp', f'{a.id}/state.tmp', f'{a.id}/files/4-4.tmp', f'{a.id}/files/4-4.seen', '6-6/tokens', '6-6/state-12', '6-6/memory.kv', '6-6/files/2-2', '6-7/chat.json.tmp', '.new-8-8/chat.json', '.files/2-2.tmp', '.files/2-3.seen'): put(os.path.join(h, p))
        os.makedirs(os.path.join(h, '6-8')); put(os.path.join(h, '.files', '2-4'), hours=49); put(os.path.join(h, '.files', '2-4.seen'), hours=49)
        ours = [os.path.join(d, 'notes.txt'), os.path.join(d, 'Fotos', 'chat.json.tmp'), os.path.join(h, 'x.tmp'), os.path.join(h, '9-9', 'memory.kv'), os.path.join(h, '9-9', 'Brief.doc'), os.path.join(mine, 'notiz.tmp'), os.path.join(d, 'state.tmp')]; [put(p, hours=9999) for p in ours]
        t = time.time(); s.start(); first = time.time() - t; quiet(s); left = tree(d); wrong = sorted(set(left) - set(now)); known = sorted(os.path.relpath(p, d).replace(os.sep, '/') for p in ours)
        check(wrong == known, 'after a start only what somebody else has put there is left beside it', [set(wrong) ^ set(known)]); check(not set(now) - set(left), 'and nothing that is needed is gone', set(now) - set(left)); gone = [x for x in ('6-6', '6-8', '6-7') if os.path.exists(os.path.join(h, x))]; check(not gone and not os.path.exists(os.path.join(d, 'c' * 32)), 'nor do empty folders stay', gone)
        r = send(s, b.id, 'weiter', search=True); check(r.done['read_tokens'] < r.done['total'] / 4 and [len(s.get('/api/chats/' + x)['messages']) for x in (a.id, b.id)] == [2, 4], 'the conversations go on', r.done); r = send(s, text='neu', files=[waits]); check(r.text, 'and a file that waited can still be sent')
        # Another program in the same folder removes nothing.
        put(os.path.join(h, '.rules.tmp')); put(os.path.join(h, '6-6', 'tokens'))
        with Server(program, pack, d, '--ctx', '4096', '--search', 'off') as two: quiet(two); check(all(os.path.exists(os.path.join(h, x)) for x in ('.rules.tmp', '6-6/tokens')), 'a second program leaves the folder of the first one alone')
        s.end(); s.start(); quiet(s); check(not [x for x in ('.rules.tmp', '6-6') if os.path.exists(os.path.join(h, x))], 'a later start removes it')
        s.ask('POST', '/api/rules', {'text': ''}); quiet(s); check(not [x for x in os.listdir(h) if x.startswith('.start-')], 'without rules the beginning made for them goes', os.listdir(h))
        for c in s.get('/api/chats'): s.ask('DELETE', '/api/chats/' + c['id'])
        quiet(s); left = [x for x in tree(h) if x != '.rules']; check(left == [x for x in (os.path.relpath(p, h).replace(os.sep, '/') for p in sorted(ours)) if x[:2] != '..'], 'of deleted conversations nothing is left', left)

def beside(pack, d):  # the folder with the model, and the profile with the key
    os.makedirs(d); mine = os.path.join(d, 'model.mkp'); shutil.copyfile(pack, mine); part = 'Qwen4-35B-A3B-abliterated-UD-Q6_K.gguf'
    go = {'old.mkp.part': 2}; stay = {'new.mkp.part': 0, 'film.mkv.part': 9999, 'size-test.txt': 9999, 'other.gguf.part': 9999, 'mine.gguf': 9999, 'size-test': 9999}
    for n, h in {**go, **stay}.items(): put(os.path.join(d, n), hours=h)
    with Server(program, mine, os.path.join(d, 'chats')) as s:
        quiet(s); p = os.path.join(s.profile.name, 'modelkaizo'); check(set(os.listdir(d)) == {'model.mkp', 'chats', *stay}, 'of a folder with models only what is ours goes', os.listdir(d)); s.end()
        os.remove(os.path.join(d, 'size-test')); open(os.path.join(d, 'size-test'), 'wb').close()
        for n, h in {'part-0123456789abcdef': 2, 'part-1123456789abcdef': 0, 'code-' + 'a' * 64: 2, 'part-x': 99, 'letter': 99}.items(): put(os.path.join(p, n), hours=h)
        s.start(); quiet(s); check(set(os.listdir(p)) == {'secret', 'relay', 'part-1123456789abcdef', 'part-x', 'letter'}, 'and of the folder with the key', os.listdir(p)); check(not os.path.exists(os.path.join(d, 'size-test')), 'what a test of the disk left goes')

def killed(pack, d, eyes):  # stopped at any moment of anything; after the next start nothing half done is left, and whatever was answered is there
    rng = random.Random(seed)
    with Server(program, pack, d, '--ctx', '4096', '--search', 'https://127.0.0.1:1/', '--vision', eyes) as s:
        quiet(s); answered = {}; bad = []; done = [0]
        def work():
            try:
                while True:
                    ids = [c['id'] for c in s.get('/api/chats')]; files = [rng.choice((text, lambda s, x: picture(s)))(s, 'w ' * rng.randrange(1, 300)) for _ in range(rng.randrange(3))]; what = rng.random()
                    if ids and what < 0.1: x = rng.choice(ids); gone.add(x); s.ask('DELETE', '/api/chats/' + x); continue
                    if what < 0.3: s.ask('POST', '/api/rules', {'text': f'Regel {rng.randrange(3)}' * rng.randrange(2)})
                    if files and what < 0.4: s.ask('DELETE', '/api/files/' + files[0]); continue
                    if files and what < 0.6: [(s.ask('GET', '/api/files/' + f), s.ask('POST', '/api/early', {'chat': '1-1', 'files': files, 'text': 'a', 'options': {'search': True}}), time.sleep(0.05)) for f in files for _ in range(3)]
                    e = send(s, rng.choice([x for x in ids if x not in gone] + ['']) if rng.random() < 0.7 else '', f'w{rng.randrange(99)} ' * rng.randrange(1, 60), files, search=rng.random() < 0.5); answered[e.id] = len(s.get('/api/chats/' + e.id)['messages']); done[0] += 1
            except Exception: pass  # stopped
        for n in range(kills):
            gone = set(); j = threading.Thread(target=work); j.start(); time.sleep(rng.uniform(0.02, 2.5)); s.end(); j.join(); s.start(); quiet(s)
            wrong = odd(tree(d), CHATS) + whole(s, d); have = {c['id']: len(s.get('/api/chats/' + c['id'])['messages']) for c in s.get('/api/chats')}; wrong += [(i, k, have.get(i)) for i, k in answered.items() if i not in gone and have.get(i, 0) < k]; [answered.pop(i, None) for i in gone]
            if wrong: bad.append((n, wrong))
        check(not bad, f'{kills} stops at any moment leave nothing half done and lose nothing (seed {seed}, {done[0]} answers)', bad)

with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as d:
    pack, sees = make(program, d, 'm', 'qwen4exp'), make(program, d, 'n', 'qwen4exp', json.dumps({x: 'tick ' for x in ('<think>', '</think>', 'tick ')})); eyes = os.path.join(d, 'eyes.gguf'); subprocess.run([sys.executable, os.path.join(os.path.dirname(os.path.abspath(__file__)), 'tiny', 'make_tiny_vision.py'), eyes], check=True)
    check.attempt('remains', lambda: remains(pack, os.path.join(d, 'a'))); check.attempt('beside', lambda: beside(make(program, d, 'l', 'llama'), os.path.join(d, 'c'))); check.attempt('killed', lambda: killed(sees, os.path.join(d, 'b'), eyes))
sys.exit(check.bad != 0)
