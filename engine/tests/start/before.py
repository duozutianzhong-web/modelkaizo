# From an earlier version to this one: before.py OLD NEW [TRIAL_OF_OLD TRIAL_OF_NEW]. OLD and NEW are programs, the others what `modelkaizo_trial` makes of them.
# The earlier one is used as a person uses it, then the new one takes its place. Every conversation has to be there again, in the folder where it was,
# and also when the earlier program comes back. With the trials the new version comes by the button for updates, once also one that does not work.
import ast, hashlib, os, shutil, sys, types
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')); from tools import *
OLD, NEW, *TRIALS = map(os.path.abspath, sys.argv[1:]); windows = os.name == 'nt'; NAME = 'modelkaizo' + '.exe' * windows; START = 'start.bat' if windows else 'start.sh'; check = Checks(); sys.stdout.reconfigure(encoding='utf-8')

class Person:  # with a folder for the program, a profile, and a model somewhere: beside the program, on another drive, or, as OneDrive copies the folder, in the profile
    def __init__(s, d, where):
        s.d = d; s.where = where; s.at = os.path.join(d, 'cloud', 'わたしの modelkaizo'); s.profile = os.path.join(d, 'profile'); s.here = os.path.join(d, 'here'); s.models = {'beside': os.path.join(s.at, 'models'), 'far': os.path.join(d, 'D', 'models'), 'cloud': os.path.join(s.profile, 'modelkaizo', 'models')}[where]
        [os.makedirs(x) for x in (s.at, s.profile, s.here, s.models)]; s.pack = os.path.join(s.models, 'tiny.mkp'); shutil.copy(store, s.pack); put(os.path.join(s.at, START)); s.chats = os.path.join(s.models, 'chats'); s.me = ''
    def program(s, file, at=None):
        for i in range(50):  # Windows holds a program for a moment after it has ended
            try: shutil.copyfile(file, os.path.join(at or s.at, NAME)); os.chmod(os.path.join(at or s.at, NAME), 0o755); return
            except OSError: time.sleep(0.1)
        raise RuntimeError('the program cannot be replaced')
    def start(s, answers=(), at=None, *more): return Opened(s, list(answers), at or s.at, more)
class Opened(Server):
    def __init__(s, p, answers, at, more):
        s.port = free_port(); s.said = tempfile.TemporaryFile('w+', encoding='utf-8', errors='replace'); s.how = [os.path.join(at, NAME), 'start', '--port', str(s.port), '--ram', '1', '--ctx', '4096', '--threads', '1', '--search', 'off', *(more or ('--update', 'off'))]; s.answers = answers; s.chats = p.chats
        s.here = p.here if at == p.at else at  # start.bat goes to its own folder; the first one is started from elsewhere
        s.env = {**os.environ, **at_home(p.profile), 'NO_PROXY': '127.0.0.1', 'no_proxy': '127.0.0.1', **({'OneDrive': os.path.join(p.d, 'cloud')} if p.where == 'cloud' else {})}; s.me = p.me or secrets.token_hex(32); s.start()
        try:
            if not p.me: s.me = p.me = json.loads(s.ask('POST', '/api/enter', {'code': re.findall(r'#code=(\w+)', s.words())[-1]})[1])['secret']
        except BaseException: s.end(); raise
    def start(s):
        s.p = subprocess.Popen(s.how, stdin=subprocess.PIPE, stdout=s.said, stderr=s.said, env=s.env, cwd=s.here, start_new_session=not windows); s.p.stdin.write(('\n'.join(s.answers) + '\n').encode()); s.p.stdin.close()
        for _ in range(3000):
            try: s.get('/api/status'); return
            except OSError: time.sleep(0.02)
            if s.p.poll() is not None: break
        s.end(); raise RuntimeError('the server does not answer: ' + s.words())
    def end(s): subprocess.run(['taskkill', '/T', '/F', '/PID', str(s.p.pid)], capture_output=True) if windows else s.p.poll() is None and os.killpg(s.p.pid, 9); s.p.wait()  # with the one that watches over updates
    def __exit__(s, *_): s.end(); s.said.close()
    def all(s): return {c['id']: [(m['role'], m.get('content'), [f['id'] for f in m.get('files', [])]) for m in s.get('/api/chats/' + c['id'])['messages']] for c in s.get('/api/chats')}

def kept(d): return {x: hashlib.sha256(open(os.path.join(d, x), 'rb').read()).hexdigest() for x in tree(d) if re.search(r'/(chat\.json|\.rules|files/[^/.]+)$', x)}  # what nobody can make again
def talk(s, text='alte Frage'):  # with a file, in two turns
    a = send(s, text=text, files=[globals()['text'](s, 'eins zwei drei')]); send(s, a.id, 'und weiter'); quiet(s); return a.id
def lost(before, now): return {i: [m, now.get(i)] for i, m in before.items() if now.get(i, [])[:len(m)] != m}

def replaced(d, where):  # by hand, as the guide allows
    p = Person(d, where); p.program(OLD)
    with p.start(['2', p.pack]) as s: s.ask('POST', '/api/rules', {'text': 'kurz'}); a, b = talk(s), talk(s, 'zweite'); had = s.all(); check(len(had) == 2 and s.get('/api/status')['version'] != '', f'{where}: the earlier version has two conversations', had)
    was = kept(p.chats); check(len(was) == 5, f'{where}: in the folder of the model', tree(p.d)); p.program(NEW)
    with p.start() as s:
        quiet(s); now = s.all(); check(now == had and 'どのモデル' not in s.words(), f'{where}: the new one shows both and asks nothing', [had, now, s.words()]); check(kept(p.chats) == was, f'{where}: no file of them has been moved, changed or deleted', [was, kept(p.chats)]); check(s.get('/api/rules')['text'] == 'kurz', f'{where}: what the person wants is known')
        send(s, a, 'noch eine'); c = talk(s, 'neue'); s.ask('POST', '/api/place', {}); quiet(s); had = s.all(); e = s.events(b, 'wird unterbrochen', max_tokens=500); next(e); s.end()  # killed in an answer, after the button that makes room
    with p.start() as s: quiet(s); now = s.all(); check(not lost(had, now) and len(now) == 3, f'{where}: also after the program was killed', lost(had, now)); send(s, b, 'geht es?'); quiet(s); had = s.all()
    check(not [x for x in was if not os.path.exists(os.path.join(p.chats, x))] and len(os.listdir(home(p.chats))) >= 3, f'{where}: and they are where they were', tree(p.d)); p.program(OLD)
    with p.start(['1'] if where == 'cloud' else []) as s: quiet(s); now = s.all(); check(not lost(had, now) and len(now) == 3, f'{where}: the earlier version opens them, too, with what has been added', [lost(had, now), s.words()])
    # For folders that OneDrive copies there is one place in the profile, with the model in it: then it is the usual question for the model that Enter answers.
    b = os.path.join(p.d, 'cloud', 'neu'); os.makedirs(b); put(os.path.join(b, START)); p.program(NEW, b)
    with p.start([''], b) as s: quiet(s); now = s.all(); check(not lost(had, now) and len(now) == 3 and tree(b) == sorted([NAME, START] + ['settings.txt'] * (where != 'cloud')) and ('どのモデル' in s.words()) == (where == 'cloud'), f'{where}: a new folder goes on with them and the model after one Enter', [lost(had, now), tree(b), s.words()])

def beside(d):  # as Windows unpacks the next archive when the earlier one is still there; the earlier version has left no word of where it was
    p = Person(d, 'beside'); dl = os.path.join(d, 'Downloads'); a, b = (os.path.join(dl, x, 'modelkaizo') for x in ('modelkaizo-windows', 'modelkaizo-windows (1)'))
    for x, f in ((a, OLD), (b, NEW)): os.makedirs(x); put(os.path.join(x, START)); p.program(f, x)
    pack = os.path.join(a, 'models', 'tiny.mkp'); os.makedirs(os.path.dirname(pack)); shutil.copy(store, pack); p.chats = os.path.join(a, 'models', 'chats')
    with p.start(['1'], a) as s: talk(s); had = s.all()
    was = kept(p.chats); whole = tree(a)
    with p.start([''], b) as s: quiet(s); now = s.all(); w = s.words(); check(now == had and f'見つかりました: {a}。' in w and 'どのモデル' not in w and kept(p.chats) == was, 'beside 1.0.0: the new one goes on with its model and conversations after one Enter', [had, now, w]); talk(s, 'neue'); had = s.all()
    check(tree(b) == sorted([NAME, START, 'settings.txt']) and not set(whole) - set(tree(a)), 'beside 1.0.0: nothing is copied and nothing taken away', [tree(b), tree(a)])
    with p.start([], b) as s: quiet(s); check(s.all() == had and '見つかりました' not in s.words(), 'beside 1.0.0: then it asks no more', s.words())
    with p.start([], a) as s: quiet(s); check(not lost(had, s.all()), 'beside 1.0.0: the earlier one can still be used', s.words())

def updated(d, where, does):  # by the button
    old, new = map(module, TRIALS); r = old.Releases(); r.has['1.1.0'] = old.archive(new.program('1.1.0', **{'from': r.at}, **({'does': does} if does else {}))); p = Person(d, where); f = os.path.join(d, 'old'); open(f, 'wb').write(old.program('1.0.0', **{'from': r.at})); p.program(f); what = f'{where}, {"a new version that does not work" if does else "by the button"}'
    def until(s, ok):
        for _ in range(1200):
            try:
                if ok(x := s.get('/api/status')): return x
            except (OSError, ValueError): pass
            time.sleep(0.1)
        raise RuntimeError(f'{what}: {s.words()}')
    with p.start(['2', p.pack], None, '--update', 'on') as s:
        a = talk(s); had = s.all(); was = kept(p.chats); until(s, lambda x: x['update']['step'] == 'offered'); s.ask('POST', '/api/update', {'install': True}); until(s, (lambda x: x['version'] == '1.0.0' and 'why' in x['update']) if does else lambda x: x['version'] == '1.1.0'); quiet(s)
        now = s.all(); check(now == had and kept(p.chats) == was, f'{what}: the conversation is there, untouched', [had, now, s.words()]); send(s, a, 'noch eine'); quiet(s); had = s.all()
    with p.start(['1'] if does and where == 'cloud' else [], None, '--update', 'on') as s: quiet(s); now = s.all(); check(not lost(had, now) and s.get('/api/status')['version'] == ('1.0.0' if does else '1.1.0'), f'{what}: and when it is opened again', [lost(had, now), s.words()]); print(f'       asked for the model again: {"どのモデル" in s.words()}')
def module(trial):  # update.py up to its first case, for this program
    m = types.ModuleType('update'); m.__file__ = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'update.py'); a = ast.parse(open(m.__file__, encoding='utf-8').read()); a.body = a.body[:next(i for i, x in enumerate(a.body) if isinstance(x, ast.With))]
    given = sys.argv; sys.argv = ['update.py', trial]; exec(compile(a, m.__file__, 'exec'), m.__dict__); sys.argv = given; return m

with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as d:
    store = make(OLD, d, 'tiny', 'llama')
    check.attempt('beside 1.0.0', lambda: beside(os.path.join(d, 'two')))
    for w in ('beside', 'far', 'cloud'):
        check.attempt(f'{w}: replaced', lambda: replaced(os.path.join(d, w), w))
        for does in ('', 'ends') if TRIALS else (): check.attempt(f'{w}: updated {does}', lambda: updated(os.path.join(d, w + 'u' + does), w, does))
sys.exit(check.bad != 0)
