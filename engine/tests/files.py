# That every file the program makes lies where it belongs, and goes when nothing needs it any more: files.py PROGRAM [KILLS] [SEED] [OLDER]
# OLDER: an earlier version of the program. It writes the conversations that this one cleans up, and has to read them afterwards.
# See also places.py. What is allowed in a folder is written down in tools.py, apart from places.h: whatever else turns up is a fault.
import hashlib, os, random, re, shutil, sys, tempfile, threading, time
from tools import *
program = os.path.abspath(sys.argv[1]); kills = int(sys.argv[2]) if len(sys.argv) > 2 else 12; seed = int(sys.argv[3]) if len(sys.argv) > 3 else time.time_ns() % 100000; older = os.path.abspath(sys.argv[4]) if len(sys.argv) > 4 else program; check = Checks()

def whole(s, d):  # every folder of a conversation is one, and every file in it belongs to a question
    h = [os.path.join(d, x) for x in os.listdir(d) if re.fullmatch(OWNER, x)]; there = {x for p in h for x in os.listdir(p) if re.fullmatch(ID, x)}; known = {c['id']: s.get('/api/chats/' + c['id']) for c in s.get('/api/chats')}
    files = {i: sorted(f['id'] for m in c['messages'] for f in m.get('files', [])) for i, c in known.items()}; lie = {i: sorted(x for x in os.listdir(os.path.join(p, i, 'files')) if '.' not in x) if os.path.exists(os.path.join(p, i, 'files')) else [] for p in h for i in there if os.path.exists(os.path.join(p, i))}
    return [there, set(known), files, lie] if there != set(known) or files != lie else []

def remains(pack, d):  # what earlier versions, a stop, or a deleted conversation have left
    with Server(program, pack, d, '--ctx', '8192', '--search', 'https://127.0.0.1:1/') as s:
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
        put(os.path.join(h, b.id, 'files', '5-5')); r = send(s, b.id, 'weiter', search=True); quiet(s); check(not os.path.exists(os.path.join(h, b.id, 'files', '5-5')), 'a file whose question was never written goes with the next one'); check(r.done['read_tokens'] < r.done['total'] / 4 and [len(s.get('/api/chats/' + x)['messages']) for x in (a.id, b.id)] == [2, 4], 'the conversations go on', r.done); r = send(s, text='neu', files=[waits]); check(r.text, 'and a file that waited can still be sent')
        # Another program in the same folder removes nothing.
        put(os.path.join(h, '.rules.tmp')); put(os.path.join(h, '6-6', 'tokens'))
        with Server(program, pack, d, '--ctx', '8192', '--search', 'off') as two: quiet(two); check(all(os.path.exists(os.path.join(h, x)) for x in ('.rules.tmp', '6-6/tokens')), 'a second program leaves the folder of the first one alone')
        s.end(); os.chmod(mine, 0o300); blind = not os.access(mine, os.R_OK); s.start(); quiet(s); check(not [x for x in ('.rules.tmp', '6-6') if os.path.exists(os.path.join(h, x))], 'a later start removes it')
        if blind: check(os.path.exists(mine), 'a conversation whose folder the system does not list just now stays')  # not as root, nor on Windows
        os.chmod(mine, 0o700)
        s.ask('POST', '/api/rules', {'text': ''}); quiet(s); check(not [x for x in os.listdir(h) if x.startswith('.start-')], 'without rules the beginning made for them goes', os.listdir(h))
        for c in s.get('/api/chats'): s.ask('DELETE', '/api/chats/' + c['id'])
        quiet(s); left = [x for x in tree(h) if x != '.rules']; check(left == [x for x in (os.path.relpath(p, h).replace(os.sep, '/') for p in sorted(ours)) if x[:2] != '..'], 'of deleted conversations nothing is left', left)

SEALED = 'import { tunnel } from %r; const [port, engine, secret] = process.argv.slice(1), plain = fetch; globalThis.fetch = (u, o) => plain(`http://127.0.0.1:${port}${u}`, o); console.log(await (await tunnel(engine, secret)("/api/place")).text())'
def amounts(pack, d):  # what the page says of the disk, and its button
    with Server(program, pack, d, '--ctx', '8192', '--search', 'https://127.0.0.1:1/') as s:
        quiet(s); guest = s.me; own = s.me = json.loads(s.ask('POST', '/api/enter', {'code': re.findall(r'#code=(\w+)', s.words())[-1]})[1])['secret']; size = lambda names: sum(os.stat(os.path.join(d, x)).st_blocks * 512 if hasattr(os, 'getuid') else os.path.getsize(os.path.join(d, x)) for x in names)
        long = send(s, text='lang ' * 5000); first = send(s, text='eins ' * 300, files=[text(s, 'x ' * 99)]); s.me = guest; other = send(s, text='zwei ' * 300); s.me = own; last = send(s, text='drei ' * 300); quiet(s); h = {x: next(os.path.join(d, a, x) for a in os.listdir(d) if os.path.exists(os.path.join(d, a, x))) for x in (long.id, first.id, other.id, last.id)}; [put(os.path.join(x, 'state-7'), os.urandom(40000)) for x in h.values()]  # so small a model reads so fast that it saves none by itself
        for _ in range(100):  # until nothing goes while it is counted: the program saves the last conversation once it has time
            p = s.get('/api/place'); all = tree(d); again = [x for x in all if re.search(r'/(state-\d+|memory\.\w+|state)$|\.seen$', x)]
            try: size(all)
            except FileNotFoundError: time.sleep(0.05); continue
            if tree(d) == all: break
        check(abs(p['again'] - size(again)) < 9999 + p['again'] * (os.name == 'nt') and abs(p['chats'] - size(set(all) - set(again))) < 9999 + 9 * (os.name == 'nt') * p['chats'] and p['models'] >= os.path.getsize(pack) and p['updates'] == 0 and [os.path.realpath(x) for x in p['places']] == [os.path.realpath(x) for x in (d, os.path.dirname(pack))], 'says how much there is of everything, and where', [p, size(again), size(set(all) - set(again))])
        s.me = guest; g = s.get('/api/place'); check(set(g) == {'chats', 'again'} and 0 < g['again'] < p['again'] and 0 < g['chats'] < p['chats'], 'to somebody else only what is his', g); s.me = own
        if shutil.which('node'):
            link = subprocess.run([program, 'link'], capture_output=True, encoding='utf-8', env=s.env).stdout.strip()[2:]; r = subprocess.run(['node', '--input-type=module', '-e', SEALED % ('file://' + os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'web', 'tunnel.js').replace(os.sep, '/')), str(s.port), link, own], capture_output=True, encoding='utf-8'); check(json.loads(r.stdout or '{}').get('models') == p['models'] and 'places' not in r.stdout, 'and where it lies to nobody who comes through a relay', r.stdout + r.stderr)
        saves = lambda: {x for x, p in h.items() if any(f.startswith('state-') for f in os.listdir(p))}; had = saves()
        s.me = guest; s.ask('POST', '/api/place', {}); check(saves() == had - {other.id} and s.get('/api/place')['again'] == 0, 'he removes only his own', [had, saves()]); s.me = own; s.ask('POST', '/api/place', {}); quiet(s); left = saves(); check(left == {long.id, last.id}, 'the owner that of all, but not of an open or a very long one', [had, left]); check(not [x for x in os.listdir(d) if x.startswith('.start-')], 'with what was prepared')
        r = send(s, first.id, 'weiter'); check(r.done['read_tokens'] > 300 and len(s.get('/api/chats/' + first.id)['messages']) == 4, 'the conversation goes on all the same', r.done)

def beside(pack, d):  # the folder with the model, and the profile with the key
    os.makedirs(d); mine = os.path.join(d, 'model.mkp'); shutil.copyfile(pack, mine); part = 'Qwen4-35B-A3B-abliterated-UD-Q6_K.gguf'
    go = {'old.mkp.part': 2, 'lost.mkp.part': 400, 'lost.mkp.part.plan': 500, 'x.mkp.piece-5-0': 2, 'x.mkp.part.plan.new': 2}; stay = {'new.mkp.part': 0, 'on.mkp.part': 300, 'on.mkp.part.plan': 400, 'y.mkp.piece-5-0': 0, 'film.mkv.part': 9999, 'size-test.txt': 9999, 'other.gguf.part': 9999, 'mine.gguf': 9999, 'size-test': 9999}
    for n, h in {**go, **stay}.items(): put(os.path.join(d, n), hours=h)
    with Server(program, mine, os.path.join(d, 'chats')) as s:
        quiet(s); p = os.path.join(s.profile.name, 'modelkaizo'); check(set(os.listdir(d)) == {'model.mkp', 'chats', *stay}, 'of a folder with models only what is ours goes', os.listdir(d)); s.end()
        os.remove(os.path.join(d, 'size-test')); open(os.path.join(d, 'size-test'), 'wb').close()
        for n, h in {'part-0123456789abcdef': 2, 'part-1123456789abcdef': 0, 'code-' + 'a' * 64: 2, 'part-x': 99, 'letter': 99}.items(): put(os.path.join(p, n), hours=h)
        s.start(); quiet(s); check(set(os.listdir(p)) == {'secret', 'part-1123456789abcdef', 'part-x', 'letter'}, 'and of the folder with the key', os.listdir(p)); check(not os.path.exists(os.path.join(d, 'size-test')), 'what a test of the disk left goes')

def killed(pack, d, eyes):  # stopped at any moment of anything; after the next start nothing half done is left, and whatever was answered is there
    rng = random.Random(seed)
    with Server(program, pack, d, '--ctx', '8192', '--search', 'https://127.0.0.1:1/', '--vision', eyes) as s:
        quiet(s); answered = {}; bad = []; done = [0]; early = [0]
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
            for i, lie in (whole(s, d) or [{}] * 4)[3].items():  # a stop between a file and its question, which comes after it: the next question there removes it
                if set(lie) > {f['id'] for m in s.get('/api/chats/' + i).get('messages', []) for f in m.get('files', [])}: send(s, i, 'weiter'); quiet(s); early[0] += 1
            wrong = odd(tree(d), CHATS) + whole(s, d); have = {c['id']: len(s.get('/api/chats/' + c['id'])['messages']) for c in s.get('/api/chats')}; wrong += [(i, k, have.get(i)) for i, k in answered.items() if i not in gone and have.get(i, 0) < k]; [answered.pop(i, None) for i in gone]
            if wrong: bad.append((n, wrong))
        check(not bad, f'{kills} stops at any moment leave nothing half done and lose nothing (seed {seed}, {done[0]} answers, {early[0]} files ahead of their question)', bad)

KEPT = r'(.+/)?(chat\.json|tokens|\.rules|\.notes|\.notes-index/[^/]+|\.notes-undo/([0-9a-f]{20}|own)|files/[0-9a-z-]+)'; YEAR = 24 * 365.25
def years(pack, d, eyes, older):  # the folder of a server for several people, whose conversations are up to ten years old, after a clock that was right, five years ahead and one behind. `older`: the version that has made it, and has to be able to read it afterwards
    room = lambda names: {x: hashlib.sha256(open(os.path.join(d, x), 'rb').read()).hexdigest() for x in names if re.fullmatch(KEPT, x)}
    def turn(hours):  # the same as turning the clock: of everything only the age changes
        for a, dirs, files in os.walk(d, topdown=False): [os.utime(p, (os.stat(p).st_mtime - hours * 3600,) * 2) for p in (os.path.join(a, x) for x in dirs + files)]
    def large(path, hours):  # takes 400 MB, and nearly none of the disk
        if os.path.exists(path): os.remove(path)
        if os.name == 'nt': subprocess.run(['fsutil', 'file', 'createnew', path, str(400 << 20)], check=True, capture_output=True)  # Python would write all of it there
        else: put(path, b''); os.truncate(path, 400 << 20)
        os.utime(path, (time.time() - hours * 3600,) * 2)
    def states():
        try: return sum(os.path.getsize(os.path.join(d, x)) for x in tree(d) if '/state-' in x and x[0] != '.')
        except FileNotFoundError: return 2e9  # one is being removed
    def everything(s):  # of everybody: his rules, his list and his conversations
        r = {}
        for s.me in people: r[s.me] = [s.get('/api/rules'), [(c, s.get('/api/chats/' + c['id'])) for c in s.get('/api/chats')]]
        return r
    how = ('--shared', '--ctx', '1048576', '--ram', '5', '--threads', '4', '--io', '8', '--vision', eyes, '--search', 'https://127.0.0.1:1/'); people = [secrets.token_hex(32) for _ in range(4)]; days = {'MK_DAY': '0.3'}
    with Server(older, pack, d, *how) as s:
        quiet(s); chats = {}; ages = (0, 40 * 24, 4 * YEAR, 10 * YEAR)
        for n, s.me in enumerate(people):
            before = set(os.listdir(d)); s.ask('POST', '/api/rules', {'text': f'Regel {n}' * (n % 2)}); chats[s.me] = [send(s, text=f'{n} {i} ' * 200, files=[f(s) for f in (lambda s: text(s, 'w ' * 99), picture)[:i]], search=not i).id for i in range(3)]; send(s, chats[s.me][0], 'noch eine')
        subprocess.run([older, 'link'], env=s.env, check=True, capture_output=True); profile = os.path.join(s.profile.name, 'modelkaizo'); put(os.path.join(profile, 'secret'), secrets.token_bytes(32)); age(profile, 10 * YEAR); keys = lambda: {x: open(os.path.join(profile, x), 'rb').read() for x in ('secret', 'relay')}; key = keys()
        quiet(s); had = everything(s); s.end(); h = [next(os.path.join(d, a) for a in os.listdir(d) if os.path.exists(os.path.join(d, a, chats[x][0]))) for x in people]
        for n, x in enumerate(people): age(h[n], ages[n]); put(os.path.join(h[n], '.notes'), 'x', ages[n]); put(os.path.join(h[n], '.notes-index', 'a'), 'x', ages[n])
        for n, turned in enumerate((0, 5 * YEAR, -YEAR)):
            fresh = lambda *names: [os.path.join(d, *x.split('/')) for x in names]; one, two = (os.path.basename(x) for x in h[1:3]); a, b = chats[people[1]][2], chats[people[2]][2]; f = next(x for x in os.listdir(os.path.join(h[1], a, 'files')) if '.' not in x)
            left = fresh('.need.kv', '.need.rec', '.need.json.tmp', '.gone/1-1/chat.json', '.start-00000000000000bb/memory.kv', f'{"c" * 32}/5-5/tokens', f'{one}/.rules.tmp', f'{one}/.files/2-2', f'{one}/.files/2-3.tmp', f'{one}/{a}/chat.json.tmp', f'{one}/{a}/state-99.tmp', f'{one}/{a}/files/4-4.tmp', f'{one}/6-6/tokens', f'{one}/6-6/files/2-2', f'{two}/.new-8-8/chat.json'); [put(p, hours=9999) for p in left]
            [large(os.path.join(h[x], c, 'state-7'), ages[x]) for x in (1, 2, 3) for c in chats[people[x]][:1]]; large(os.path.join(h[1], a, 'files', f + '.seen'), 24 * 99); shutil.copytree(os.path.join(d, next(x for x in os.listdir(d) if x.startswith('.start-'))), os.path.join(d, '.start-00000000000000aa')); age(os.path.join(d, '.start-00000000000000aa'), 24 * 40)
            ours = fresh('notes.txt', 'Fotos/a.jpg', f'{one}/9-9/chat.json', f'{one}/9-8/Brief.doc', f'{one}/{a}/notiz.tmp', f'{two}/{b}/files/alt.txt'); [put(p, hours=9 * YEAR) for p in ours]; [os.makedirs(os.path.join(d, x), exist_ok=True) for x in ('leer', os.path.join(one, 'leer'))]; [put(os.path.join(h[x], '.files', '3-3'), hours=49 * x) for x in (0, 1)]
            turn(turned); before = tree(d); whole_before = room(before); left += [os.path.join(d, x) for x in before if x.endswith('/.files/3-3') and time.time() - os.path.getmtime(os.path.join(d, x)) > 48 * 3600]; s.how[0], s.env = program, {**s.env, **days}; s.start(); quiet(s); now = tree(d); gone = set(before) - set(now); names = {os.path.relpath(p, d).replace(os.sep, '/') for p in left}; what = ('the clock is right', 'the clock is five years ahead', 'the clock is one year behind')[n]
            extra = {x for x in gone - names if not re.fullmatch(r'(.+/)?\.start-.+|.+\.seen', x)}; check(not extra and names <= gone and all(os.path.exists(p) for p in ours), f'{what}: only remains go at a start', [extra, names - gone])
            check(all(os.path.isdir(os.path.join(d, x)) for x in ('leer', os.path.join(one, 'leer'))), 'and no empty folder of somebody else')
            put(os.path.join(h[3], '6-7', 'tokens'), hours=turned + 9999); put(os.path.join(h[3], '6-8', 'files', '1-1.tmp'), hours=turned + 9999); t = time.time()
            while time.time() - t < 20 and any(os.path.exists(os.path.join(h[3], x)) for x in ('6-7', '6-8')): time.sleep(0.05)
            check(not [x for x in ('6-7', '6-8') if os.path.exists(os.path.join(h[3], x))], 'the daily clean-up does its work')
            s.me = people[0]; long = send(s, text='lang ' * 3000); send(s, long.id, 'und ' * 1000)
            while time.time() - t < 40 and states() > 1e9: time.sleep(0.05)
            check(400e6 < states() < 1e9, 'of the states of conversations that are not open 1 GB stays', states()); s.ask('DELETE', '/api/chats/' + long.id)
            for s.me in people: s.ask('POST', '/api/place', {})
            quiet(s); after = room(tree(d)); lost = {x for x in whole_before if after.get(x) != whole_before[x] and x not in names}; check(not lost, 'of what cannot be made again nothing is gone or changed, neither at a start, daily, nor by the button', lost)
            check(everything(s) == had and keys() == key, 'everybody has all of his conversations and rules, and the keys are the same'); r = []
            for i, s.me in enumerate(people): e = send(s, chats[s.me][n], 'weiter', search=i == 0); r.append(e.id == chats[s.me][n] and e.done['type'] == 'done')
            quiet(s); had = everything(s); check(all(r) and all(len(x[1]) == 3 for x in had.values()), 'and can go on', r); s.end(); turn(-turned)
        s.how[0] = older; s.start(); quiet(s); check(everything(s) == had, 'the version that made the folder reads all of it'); r = [send(s, i, 'zurueck').done['type'] for s.me in people for i in chats[s.me]]; quiet(s); check(set(r) == {'done'} and len(r) == 12, 'and goes on with it', r)

def unread(pack, d):  # what cannot be read at one start is there at the next: conversations and rules from before they were encrypted, which are written anew then
    if os.name == 'nt' or not held_back(d): return
    for what in ('chat.json', 'files', '.rules'):
        at = os.path.join(d, what); one = os.path.join(at, '1-1'); part = os.path.join(at if what == '.rules' else one, what); f = {'id': '5-5', 'name': 'a.txt', 'kind': 'text', 'tokens': 3}
        put(os.path.join(one, 'chat.json'), json.dumps({'id': '1-1', 'title': 'alt', 'updated': 1, 'messages': [{'role': 'user', 'text': 'alt', 'files': [f]}, {'role': 'assistant', 'text': 'ja'}]})); put(os.path.join(one, 'files', '5-5'), json.dumps(f) + '\nwichtig'); put(os.path.join(at, '.rules'), 'meine Regel'); os.chmod(part, 0o300 if what == 'files' else 0)
        with Server(program, pack, at, '--ctx', '8192', '--search', 'off') as s:
            quiet(s); s.end(); part = part if os.path.exists(part) else os.path.join(home(at), '1-1', what); os.path.exists(part) and os.chmod(part, 0o700); s.start(); quiet(s); s.me = json.loads(s.ask('POST', '/api/enter', {'code': re.findall(r'#code=(\w+)', s.words())[-1]})[1])['secret']
            check(len(s.get('/api/chats/1-1').get('messages', [])) == 2 and s.get('/api/rules')['text'] == 'meine Regel' and any(re.fullmatch(OWNER + '/1-1/files/5-5', x) for x in tree(at)), f'{what} that cannot be read for a while is not taken for none', tree(at))
            h = home(at); os.chmod(h, 0); check(s.ask('GET', '/api/chats')[0] != 200 and s.ask('GET', '/api/rules')[0] != 200, 'nor all that somebody has'); os.chmod(h, 0o700)
def held_back(d):  # root can be, too
    p = os.path.join(d, 'x'); os.makedirs(p); os.chmod(p, 0); r = not os.access(p, os.R_OK); os.rmdir(p); return r

def full(pack, d):  # no room on the disk at any point of a question: what was there stays, nothing half written does, and with room it goes on
    if not sys.platform.startswith('linux'): return
    import resource
    with Server(program, pack, d, '--ctx', '8192', '--search', 'off') as s:
        s.end(); s.how = ['sh', '-c', 'trap "" XFSZ; exec "$0" "$@"', *s.how]; s.start(); quiet(s); a = send(s, text='eins ' * 100); s.ask('POST', '/api/rules', {'text': 'Regel'}); quiet(s); bad = []; ends = set(); limit = lambda n: resource.prlimit(s.p.pid, resource.RLIMIT_FSIZE, (n, resource.RLIM_INFINITY)); chat = os.path.join(home(d), a.id, 'chat.json')
        for more in (-9999, 1, 30, 300, 900, 3000, 20000, 1 << 40):  # so much longer may a file become
            had = s.get('/api/chats/' + a.id)['messages']; limit(max(0, os.path.getsize(chat) + more))
            try: r = send(s, a.id, f'frage {more} ' * 50).done['type']
            except RuntimeError: r = 'refused'
            ends.add(r); s.ask('POST', '/api/rules', {'text': 'neu' * 4000}); limit(resource.RLIM_INFINITY); quiet(s); now = s.get('/api/chats/' + a.id).get('messages', []); rule = s.get('/api/rules')['text']
            if now[:len(had)] != had or len(now) - len(had) != {'refused': 0, 'error': 1, 'done': 2}[r] or rule not in ('Regel', 'neu' * 4000) or odd(tree(d), CHATS): bad.append((more, r, len(had), len(now), rule[:9], odd(tree(d), CHATS)))
            if len(now) % 2: s.say(a.id, again=True, max_tokens=8)
            s.ask('POST', '/api/rules', {'text': 'Regel'})
        check(not bad and ends == {'refused', 'error', 'done'}, 'a full disk takes nothing of what was there', [bad, ends])

with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as d:
    pack, sees = make(program, d, 'm', 'qwen4exp'), make(program, d, 'n', 'qwen4exp', json.dumps({x: 'tick ' for x in ('<think>', '</think>', 'tick ')})); eyes = os.path.join(d, 'eyes.gguf'); subprocess.run([sys.executable, os.path.join(os.path.dirname(os.path.abspath(__file__)), 'tiny', 'make_tiny_vision.py'), eyes], check=True)
    check.attempt('remains', lambda: remains(pack, os.path.join(d, 'a'))); check.attempt('amounts', lambda: amounts(pack, os.path.join(d, 'd'))); check.attempt('beside', lambda: beside(make(program, d, 'l', 'llama'), os.path.join(d, 'c'))); check.attempt('unread', lambda: unread(pack, os.path.join(d, 'f'))); check.attempt('full', lambda: full(pack, os.path.join(d, 'g'))); check.attempt('years', lambda: years(sees, os.path.join(d, 'e'), eyes, older)); check.attempt('killed', lambda: killed(sees, os.path.join(d, 'b'), eyes))
sys.exit(check.bad != 0)
