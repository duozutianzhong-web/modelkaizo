# Updates: update.py TRIAL [CASE...], with the program that `modelkaizo_trial` makes: it says it is whatever version stands in its file, and
# takes others from the small server here, which plays the place where releases lie. The power fails after every single step once.
import ctypes, hashlib, http.client, http.server, io, json, os, re, shutil, subprocess, sys, tarfile, tempfile, threading, time, urllib.parse, zipfile
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')); from tools import *; sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..', 'tools')); import release_notes
trial = open(os.path.abspath(sys.argv[1]), 'rb').read(); windows = os.name == 'nt'; NAME = 'modelkaizo' + '.exe' * windows; ARCHIVE = 'modelkaizo-windows.zip' if windows else 'modelkaizo-linux.tar.gz'
root = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..'); START = 'start.bat' if windows else 'start.sh'; check = Checks(); sys.stdout.reconfigure(encoding='utf-8')

own = subprocess.Popen
def write(path, b):  # a program. On Linux by a process of its own: what another thread starts at this moment holds our open files for an instant, and a file that somebody writes to cannot be started ("Text file busy")
    if windows: open(path, 'wb').write(b)
    else: p = own(['dd', 'of=' + path, 'bs=1M', 'status=none'], stdin=subprocess.PIPE); p.communicate(b); assert p.returncode == 0, path
def program(version, **more):  # its file, which says that it is this version; more: from, does, cut, patience
    at = trial.index(b'MK-TRIAL|'); text = 'MK-TRIAL|' + ''.join(f'{k}={v}|' for k, v in {'version': version, **more}.items()); assert len(text) < 256 and trial.count(b'MK-TRIAL|') == 1
    return trial[:at] + text.encode().ljust(256, b'\0') + trial[at + 256:]
def archive(data):
    b = io.BytesIO(); name = 'modelkaizo/' + NAME; about = 'はじめかた'.encode() * 99
    if windows:
        with zipfile.ZipFile(b, 'w', zipfile.ZIP_DEFLATED) as z: z.writestr('modelkaizo/はじめかた.txt', about); z.writestr(name, data)
    else:
        with tarfile.open(fileobj=b, mode='w:gz', compresslevel=1) as t:
            for n, d in (('modelkaizo/about.txt', about), (name, data)): i = tarfile.TarInfo(n); i.size = len(d); i.mode = 0o755; t.addfile(i, io.BytesIO(d))
    return b.getvalue()

class Releases(http.server.ThreadingHTTPServer):  # has: version -> archive; wrong: what the list says of it; cut: how much of an archive arrives
    daemon_threads = True
    def __init__(s): super().__init__(('127.0.0.1', 0), Releases.Ask); s.has = {}; s.wrong = {}; s.cut = {}; s.slow = 0; s.asked = []; s.at = f'http://127.0.0.1:{s.server_port}'; threading.Thread(target=s.serve_forever, daemon=True).start()
    def list(s): return [{'tag_name': 'v' + v, 'draft': False, 'prerelease': False, 'published_at': '2027-01-0%dT03:04:05Z' % (i + 1), 'body': release_notes.notes('v' + v, [{'version': v, 'date': '2027-01-01', 'changes': [v + 'で直したこと', 'もう1つ']}]).replace('\n', '\r\n'),
        'assets': [{'name': 'SHA256SUMS.txt', 'size': 5, 'digest': 'sha256:' + '0' * 64, 'state': 'uploaded'}, {'name': ARCHIVE, 'size': len(b), 'state': 'uploaded', 'digest': 'sha256:' + hashlib.sha256(b).hexdigest(), **s.wrong.get(v, {})}]} for i, (v, b) in enumerate(s.has.items())]
    class Ask(http.server.BaseHTTPRequestHandler):
        def log_message(s, *a): pass
        def do_GET(s):
            r = s.server; r.asked.append((s.path, dict(s.headers))); m = re.fullmatch('/download/v([0-9.]+)/' + re.escape(ARCHIVE), s.path); body = json.dumps(r.list()).encode() if s.path == '/releases' else r.has.get(m[1]) if m else None
            s.send_response(200 if body else 404); s.send_header('Content-Length', len(body or b'')); s.end_headers()
            if not body: return
            part = body[:r.cut.get(m[1], len(body))] if m else body
            for i in range(0, len(part), 1 << 18):
                try: s.wfile.write(part[i:i + (1 << 18)])
                except OSError: return
                if m: time.sleep(r.slow)

class Place:  # a folder with the program in it, as it is unpacked, and a chat that is started from there
    all = []; slowest = (0, '')  # of all requests to it
    def __init__(s, d, releases, version='1.0.0', pack='tiny', **more):
        s.d = os.path.join(d, 'わたしの モデル'); s.releases = releases; s.port = free_port(); s.me = '1' * 64; s.p = None; s.free = False; s.env = {}; Place.all.append(s); os.makedirs(s.d, exist_ok=True)
        s.put(version, **more); shutil.copy(os.path.join(root, START), s.d); shutil.copy(PACKS[pack], s.path('m.mkp')); shutil.copy(PACKS[pack][:-4] + '.gguf', s.d) if pack != 'tiny' else None
        open(s.path('settings.txt'), 'w').write('model=m.mkp\nthreads=1\n'); s.mine = {'settings.txt', 'm.mkp', START, NAME, 'chats', 'talks.gguf', 'words.gguf', 'many.gguf'} | ({'running'} if windows else set())  # that hidden one marks the folder of conversations as taken
    def path(s, *n): return os.path.join(s.d, *n)
    def put(s, version, **more): write(s.path(NAME), program(version, **{'from': s.releases.at, **more})); os.chmod(s.path(NAME), 0o755)
    def start(s, *more, wait=True, by=None):
        s.log = open(s.d + '.log', 'a+', encoding='utf-8', errors='replace'); s.from_ = s.log.seek(0, 2); how = [s.path(by or NAME)]
        for i in range(9):  # a file that has just been written can still be open in a program that another thread is starting
            try: s.run(how, by, more); break
            except OSError:
                if i == 8: raise
                time.sleep(0.2)
        if wait: s.wait(lambda r: True)
        return s
    def run(s, how, by, more):
        s.p = subprocess.Popen((['cmd', '/c'] if by and windows else []) + how + ([] if by else ['start']) + ['--port', str(s.port), *([] if s.free else ['--ram', '1']), *([] if '--ctx' in more else ['--ctx', '1024']), '--search', 'off', *more], cwd=s.d, stdin=subprocess.DEVNULL, stdout=s.log, stderr=s.log, start_new_session=not windows, env={**os.environ, **at_home(os.path.join(os.path.dirname(s.d), 'profile')), **s.env})
    def ask(s, method, path, body=None, head={}):
        c = http.client.HTTPConnection('127.0.0.1', s.port, timeout=60); t = time.time(); at = 'no connection'; took = None
        try:
            c.connect(); at = 'no answer'; c.request(method, path, None if body is None else json.dumps(body), {'X-Secret': s.me, 'Content-Type': 'application/json', **head}); r = c.getresponse(); at = 'no end'; first = b''
            if path == '/api/send': first = r.read(1); took = time.time() - t  # an answer is written as fast as the PC can: only its beginning must not wait
            return r.status, first + r.read()
        except TimeoutError: raise RuntimeError(f'{method} {path}: {at} within a minute. {s.said()} {s.files()}')
        finally: c.close(); s.slowest = max(s.slowest, (round(took or time.time() - t, 1), f'{method} {re.sub("[0-9]+-[0-9]+", "ID", path)}, {at}'))
    def status(s): return json.loads(s.ask('GET', '/api/status')[1])
    def wait(s, ok, seconds=60):  # until its state is like that
        r = None
        for until in [time.time() + seconds]:
            while time.time() < until:
                try:
                    r = s.status()
                    if ok(r): return r
                except (OSError, http.client.HTTPException): pass
                if s.p.poll() is not None and not s.up(): break
                time.sleep(0.03)
        raise RuntimeError(f'{r and (r["version"], r.get("update"))} {s.said()} {s.files()}')
    def up(s):
        try: s.status(); return True
        except (OSError, http.client.HTTPException): return False
    def offered(s): return s.wait(lambda r: r['update']['step'] == 'offered')
    def install(s): s.offered(); assert s.ask('POST', '/api/update', {'install': True})[0] == 200
    def said(s): s.log.seek(s.from_); return s.log.read()
    def gone(s):  # until nothing of it runs any more
        try: s.p.wait(60)
        except subprocess.TimeoutExpired: raise RuntimeError(f'still runs. {s.said()} {s.files()}')
        t = time.time()
        while s.up() and time.time() - t < 10: time.sleep(0.02)
        assert not s.up(), 'it still answers'
    def end(s):  # as when its window is closed
        if s.p and s.p.poll() is None: close(s.p)
        if s.p: s.gone(); s.log.close(); s.p = None
    def files(s):
        for i in range(50):
            try: return sorted(os.listdir(s.d)), {n: s.is_(n) for n in sorted(os.listdir(s.path('updates')))} if os.path.exists(s.path('updates')) else {}
            except OSError:  # one of them has just got another name
                if i == 49: raise
                time.sleep(0.05)
    def is_(s, n):  # which version a file is
        m = re.search(rb'MK-TRIAL\|version=([0-9.]+)', open(s.path('updates', n), 'rb').read()) if n != 'running' else None; return m[1].decode() if m else ''
    def settled(s):  # the keeper has seen the answer, too
        t = time.time()
        while f'old-{NAME}' in s.files()[1] and time.time() - t < 30: time.sleep(0.05)
    def clean(s, *kept):  # nothing is left but the program, what is the person's, and in one folder what is said here
        top, inside = s.files(); return set(top) <= s.mine | {'updates'} and {k: v for k, v in inside.items() if k not in ('settings', 'running', 'ready')} == {f'{k}-{NAME}': v for k, v in kept}
    def __enter__(s): return s
    def __exit__(s, *_): s.end()
    def talk(s, **q): return json.loads(b'[' + b','.join(l[6:] for l in s.ask('POST', '/api/send', {'options': {'max_tokens': 8, 'temperature': 0}, **q})[1].split(b'\n\n') if l) + b']')

def new(d, version='1.1.0', mine='1.0.0', does='', cut='', pack='tiny'):  # releases with one version, and a place that has another one
    r = Releases(); r.has[version] = archive(program(version, **{'from': r.at}, **({'does': does} if does else {}))); return r, Place(d, r, mine, pack, **({'cut': cut} if cut else {}), **({'patience': 10} if does == 'hangs' else {}))

def listed(d):
    try: l = release_notes.read(); check(l[-1]['version'] == '1.1.0', 'web/changes.json is in order')
    except ValueError as e: check(False, str(e))
    for what, tag, l in (('another version', 'v1.0.1', [{'version': '1.0.0', 'date': '2027-01-01', 'changes': ['x']}]), ('no date', 'v1.0.0', [{'version': '1.0.0', 'date': '', 'changes': ['x']}])):
        try: release_notes.notes(tag, l); check(False, f'no release with {what}')
        except ValueError: check(True, f'no release with {what}')

def found(d):
    for n, (theirs, mine, want) in enumerate([('1.1.0', '1.0.0', True), ('1.0.0', '1.0.0', False), ('1.9.0', '1.10.0', False), ('0.9.9', '1.0.0', False), ('1.10.0', '1.9.0', True)]):
        r, p = new(os.path.join(d, str(n)), theirs, mine)
        with p.start():
            t = time.time()
            while not r.asked and time.time() - t < 20: time.sleep(0.02)
            if want: p.offered()
            else: time.sleep(1)
            u = p.status()['update']; check(u['step'] == ('offered' if want else 'none') and u.get('version') == (theirs if want else None), f'{theirs} is {"" if want else "not "}offered to {mine}', u)
            if n: continue
            check(u['changes'] == [{'version': '1.1.0', 'date': '2027-01-01', 'changes': ['1.1.0で直したこと', 'もう1つ']}], 'with what has changed', u)
            (path, head), = r.asked; check(path == '/releases' and set(head) <= {'Host', 'User-Agent', 'Accept'} and head['User-Agent'] == 'modelkaizo', 'nothing about the person or the PC is sent', head)
            here = {'Origin': f'http://127.0.0.1:{p.port}'}
            for what, head in {'another site': {'Origin': 'http://evil.example'}, 'another port': {'Origin': 'http://127.0.0.1:1'}, 'a hidden site': {'Origin': 'null'}, 'another name of the PC': {'Host': f'evil.example:{p.port}'}, 'a relay': {'X-Relay': '1'}, 'some other relay': {**here, 'X-Forwarded-For': '1.2.3.4'}, 'no secret': {'X-Secret': ''}, 'a form': {'Content-Type': 'text/plain'}}.items():
                code = p.ask('POST', '/api/update', {'install': True, 'check': False}, head)[0]; check(code == {'no secret': 401, 'a form': 400}.get(what, 403), f'a request from {what} is refused', code)
            check(p.ask('GET', '/api/update')[0] == 404, 'and there is nothing to read there'); time.sleep(0.3); u = p.status()['update']; check(u['step'] == 'offered' and u['check'] and len(r.asked) == 1, 'they have done nothing', u)
            p.ask('POST', '/api/update', {'check': False}, here); u = p.status()['update']; check(u == {'step': 'none', 'check': False, 'auto': False}, 'can be switched off', u); p.end(); n = len(r.asked); p.start(); time.sleep(1); check(len(r.asked) == n and not p.status()['update']['check'], 'and stays off')
            p.ask('POST', '/api/update', {'check': True}); p.offered(); check(True, 'and on again, which looks at once'); p.end()
            p.start('--update', 'off'); check('update' not in p.status(), 'off for good with --update off')
    with Place(os.path.join(d, 'none'), Releases()) as p:
        p.releases.shutdown(); p.releases.server_close(); p.start(); time.sleep(1.5); u = p.status()['update']; check(u == {'step': 'none', 'check': True, 'auto': False} and 'curl' not in p.said(), 'no network: nothing is said', [u, p.said()])

def changed(d):
    r, p = new(d); r.has['1.0.5'] = archive(b'x'); r.slow = 0.05
    with p.start():
        id = p.talk(text='one two')[0]['id']; before = p.ask('GET', '/api/chats/' + id)[1]; p.offered(); check([x['version'] for x in p.status()['update']['changes']] == ['1.1.0', '1.0.5'], 'the versions between are told, too')
        rules = {'text': 'いつも短く'}; p.ask('POST', '/api/rules', rules); codes = p.said().count('#code='); p.install(); steps = set()
        def seen(s): steps.add(s['update']['step']); return s['version'] == '1.1.0'
        p.wait(seen); check('loading' in steps, 'tells that it is being loaded', steps); check(p.p.poll() is None, 'the same window goes on')
        check(p.ask('GET', '/api/chats/' + id)[1] == before and json.loads(p.ask('GET', '/api/rules')[1]) == rules, 'conversations and settings are as they were'); check(p.talk(chat=id, text='three')[-1]['type'] == 'done', 'and go on')
        p.settled(); check(p.clean(('previous', '1.0.0')) and p.is_(os.path.join('..', NAME)) == '1.1.0', 'nothing is left but the version before', p.files())
        r.has = {'1.2.0': archive(program('1.2.0', **{'from': r.at}))}; p.ask('POST', '/api/update', {'check': True}); p.install(); p.wait(lambda s: s['version'] == '1.2.0'); p.settled(); check({f'previous-{NAME}': '1.1.0'}.items() <= p.files()[1].items(), 'once more in the same window', p.files())
        p.end(); p.start(); check(p.status()['version'] == '1.2.0' and p.clean(('previous', '1.1.0')), 'and the next start is the new one', p.files())

def automatic(d):
    r, p = new(d)
    with p.start():
        p.offered(); time.sleep(0.5); u = p.status()['update']; check(u['step'] == 'offered' and not u['auto'], 'nothing changes by itself at first', u); p.ask('POST', '/api/update', {'auto': True}); s = p.wait(lambda s: s['version'] == '1.1.0'); check(s['update']['auto'], 'once it is wished it does', s['update'])
        r.has = {'1.2.0': archive(program('1.2.0', **{'from': r.at, 'does': 'ends'}))}; p.end(); p.start(); s = p.wait(lambda s: 'why' in s['update'] and s['update']['step'] == 'offered'); check(s['version'] == '1.1.0' and '1.2.0' in s['update']['why'], 'also after a new start; one that fails is taken back', s['update'])
        n = len(r.asked); time.sleep(1.5); p.end(); p.start(); p.offered(); time.sleep(1); check(p.status()['version'] == '1.1.0' and not any('download' in x[0] for x in r.asked[n:]), 'and not tried again by itself', r.asked[n:])
        r.has['1.2.1'] = archive(program('1.2.1', **{'from': r.at})); p.end(); p.start(); p.wait(lambda s: s['version'] == '1.2.1'); check(True, 'but the next one is')

def refused(d):  # what is not as it should be is thrown away, and the old one goes on
    for n, (what, wrong, cut, word) in enumerate([('a wrong checksum', {'digest': 'sha256:' + 'ab' * 32}, None, '壊れて'), ('a wrong size', {'size': 5}, None, '壊れて'), ('a download that breaks off', {}, 100000, 'ダウンロードできません'), ('no checksum', {'digest': None}, None, None), ('not all there yet', {'state': 'starter'}, None, None)]):
        r, p = new(os.path.join(d, str(n))); r.wrong['1.1.0'] = wrong; r.cut = {'1.1.0': cut} if cut else {}
        with p.start():
            if word is None: time.sleep(1); check(p.status()['update']['step'] == 'none', what + ': is not offered', p.status()['update']); continue
            p.install(); u = p.wait(lambda s: 'why' in s['update'])['update']; check(word in u['why'] and u['step'] == 'offered' and p.status()['version'] == '1.0.0' and p.clean(), what + ': says so, and leaves nothing', [u, p.files()])
            if n == 2: r.cut = {}; p.install(); p.wait(lambda s: s['version'] == '1.1.0'); check(True, 'and a second attempt succeeds')
    r, p = new(os.path.join(d, 'text')); r.has['1.1.0'] = archive(b'not a program')
    with p.start(): p.install(); u = p.wait(lambda s: 'why' in s['update'])['update']; check('このPCでは動かなかった' in u['why'] and p.status()['version'] == '1.0.0' and p.clean(), 'what does not run on this PC does not take the place of what does', [u, p.files()])
    r, p = new(os.path.join(d, 'other')); r.has['1.1.0'] = archive(program('1.0.0'))
    with p.start(): p.install(); u = p.wait(lambda s: 'why' in s['update'])['update']; check(p.status()['version'] == '1.0.0' and p.clean(), 'nor another version than was told', [u, p.files()])
    if windows or os.geteuid() == 0 and not shutil.which('setpriv'): return
    r, p = new(os.path.join(d, 'locked'))  # a folder nobody may write into
    os.makedirs(p.path('chats')); os.chmod(os.path.dirname(d), 0o755); subprocess.run(['chmod', '-R', 'a+rwX', d]); os.chmod(p.d, 0o555)
    old = subprocess.Popen
    try:
        if os.geteuid() == 0: subprocess.Popen = lambda how, **k: old(['setpriv', '--reuid=65534', '--regid=65534', '--clear-groups', *how], **k)
        with p.start(): p.install(); u = p.wait(lambda s: 'why' in s['update'])['update']; check('書き込めない' in u['why'] and 'フォルダごと移して' in u['why'], 'a folder that cannot be written: says what to do', u)
    finally: subprocess.Popen = old; os.chmod(p.d, 0o755)

def back(d):  # the new version starts, but does not answer
    for does in ('ends', 'hangs'):
        r, p = new(os.path.join(d, does), does=does)
        with p.start():
            id = p.talk(text='one two')[0]['id']; before = p.ask('GET', '/api/chats/' + id)[1]; p.install(); s = p.wait(lambda s: 'why' in s['update']); check(s['version'] == '1.0.0' and '1.1.0' in s['update']['why'] and '前の版に戻しました' in s['update']['why'], f'a new version that {does}: the one before comes back and says so', s['update'])
            check(p.ask('GET', '/api/chats/' + id)[1] == before and p.clean(), 'nothing is lost, and nothing left', p.files()); s = p.offered(); check('why' in s['update'], 'it can be tried again', s['update'])

def writing(d):  # an answer is being written
    r, p = new(d, pack='talks')
    with p.start('--ctx', '100000'):
        said = []; t = threading.Thread(target=lambda: said.extend(p.talk(text='one', options={'max_tokens': 1e6, 'temperature': 0, 'effort': 'high', 'max_thoughts': 1e6}))); p.offered(); t.start(); id = p.wait(lambda s: s['answering'])['answering']; p.install(); s = p.wait(lambda s: s['update']['step'] == 'waiting')
        check(s['answering'] == id and s['version'] == '1.0.0', 'waits for the answer', s); time.sleep(0.5); check(p.status()['version'] == '1.0.0', 'as long as it takes'); check(p.ask('POST', '/api/stop', {'chat': id})[0] == 200, 'which can be stopped')
        t.join(); s = p.wait(lambda s: s['version'] == '1.1.0'); m = json.loads(p.ask('GET', '/api/chats/' + id)[1])['messages']; check(said[-1]['type'] == 'done' and m[-1]['text'] + m[-1].get('think', '') == ''.join(x.get('delta', '') for x in said) and len(m) == 2, 'then it changes, and the answer is whole', [said[-1], m[-1]])

def limited(d):  # how much memory and how many cores the program may use, chosen on the page
    r = Releases(); values = lambda s: tuple(s['limits'][k]['now'] for k in ('ram', 'threads')); mine = '# von mir\nmodel=m.mkp\n#ram=5\nctx=1024\n'; greedy = lambda p: p.talk(text='one two three', options={'max_tokens': 24, 'temperature': 0})
    def place(name, *more, pack='tiny', text=mine, **how):
        p = Place(os.path.join(d, name), r, pack=pack, **how); p.free = True; open(p.path('settings.txt'), 'w').write(text); p.start(*more); p.me = json.loads(p.ask('POST', '/api/enter', {'code': re.search(r'#code=(\w+)', p.said())[1]})[1])['secret']; return p
    kept = lambda p: open(p.path('settings.txt')).read(); wish = lambda p, **x: p.ask('POST', '/api/limits', x); told = lambda a: json.loads(a[1]).get('error', ''); lines = lambda p: set(kept(p).split('\n')); run_ = lambda p: json.loads(p.ask('GET', '/api/load')[1])['run']
    with place('all') as p:
        s = p.status()['limits']; cores = s['threads']['most']; check(values({'limits': s}) == (s['ram']['usual'], s['threads']['usual']) and 0 < s['ram']['least'] <= s['ram']['usual'] <= s['ram']['most'] and 'step' not in s, 'limits: at first as recommended', s)
        before = greedy(p); id = before[0]['id']; text = lambda a: ''.join(x.get('delta') or '' for x in a if x['type'] in ('text', 'think')); chat = p.ask('GET', '/api/chats/' + id)[1]; was = kept(p); first = run_(p)
        got = [wish(p, **{k: v}) for k, v in (('ram', '5'), ('ram', 'viel'), ('ram', 0), ('ram', -5), ('ram', 1e9), ('ram', True), ('ram', []), ('threads', 0), ('threads', 1.5), ('threads', cores + 1), ('threads', '1'), ('threads', {}))] + [wish(p), wish(p, gpu=1)]
        check(all(x[0] == 400 and told(x) for x in got) and kept(p) == was and values(p.status()) == values({'limits': s}), 'limits: letters and numbers out of range are refused', [got, kept(p)]); check('から' in told(got[4]) and 'GB' in told(got[4]), 'limits: which says what is possible', told(got[4]))
        me = p.me; p.me = '2' * 64; got = [p.ask('GET', '/api/limits')[0], wish(p, threads=1)[0], 'limits' in p.status(), 'limits' in json.loads(p.ask('GET', '/api/load')[1])]; p.me = me; got += [p.ask(m, '/api/limits', b, h)[0] for m, b in (('GET', None), ('POST', {'threads': 1})) for h in ({'X-Relay': '1'}, {'X-Forwarded-For': '1.2.3.4'}, {'Origin': 'http://evil.example'}, {'Sec-Fetch-Site': 'cross-site'})] + [p.ask('POST', '/api/limits', {'spare': True}, {'X-Relay': '1'})[0]]
        check(got == [403, 403, False, False] + [403] * 9 and kept(p) == was, 'limits: a visitor, another site and what comes through a relay neither see nor change them', got)
        a = wish(p, threads=1); s = p.wait(lambda s: s['threads'] == 1); check(a[0] == 200 and s['limits']['threads']['now'] == 1 and 'step' not in s['limits'] and lines(p) == lines(p) | set(was.split('\n')) and 'threads=1' in lines(p) and run_(p) == first, 'limits: fewer cores at once, and the lines of the person stay', [a, kept(p)]); check(text(greedy(p)) == text(before) != '', 'limits: the same answer with one core')
        a = wish(p, ram=0.8, threads=min(2, cores)); s = p.wait(lambda s: s['limits']['ram']['now'] == 0.8); check(json.loads(a[1])['step'] == 'waiting' and values(s) == (0.8, min(2, cores)) and run_(p) != first and p.p.poll() is None, 'limits: another amount of memory by a new start in the same window', [a, s['limits']])
        check(lines(p) == {*was.split('\n'), 'ram=0.8', f'threads={min(2, cores)}'} and p.clean(), 'limits: kept in the settings, and nothing is left', [kept(p), p.files()]); check(p.ask('GET', '/api/chats/' + id)[1] == chat and text(greedy(p)) == text(before), 'limits: the same conversation, and the same answer with less of both')
        p.end(); p.start(); check(values(p.status()) == (0.8, min(2, cores)), 'limits: and after the next start', p.status()['limits']); a = wish(p, ram=None, threads=None); s = p.wait(lambda s: s['limits']['ram']['now'] == s['limits']['ram']['usual']); check(kept(p) == was and s['limits']['threads']['now'] == cores, 'limits: back to what is recommended', [a, s['limits'], kept(p)])
        s = p.status()['limits']; check(s['spare'] == {'on': False, 'file': s['spare']['file'], 'system': 'Windows' if os.name == 'nt' else 'Linux'} and 'spare' not in kept(p), 'spare: off at first', s); got = [wish(p, spare=x) for x in ('on', 1, {}, [])]; check(all(x[0] == 400 and told(x) for x in got) and kept(p) == was, 'spare: only on and off', got)
        first = run_(p); a = wish(p, spare=True); s = p.wait(lambda s: s['limits']['spare']['on']); check(json.loads(a[1])['step'] == 'waiting' and run_(p) != first and lines(p) == {*was.split('\n'), 'spare=on'}, 'spare: on by a new start, and kept', [a, kept(p)])
        check(text(greedy(p)) == text(before) and s['limits']['ram']['now'] == s['limits']['ram']['usual'], 'spare: the same answer, and the limit of memory stays', s['limits']); wish(p, spare=None); p.wait(lambda s: not s['limits']['spare']['on']); check(kept(p) == was, 'spare: and off again', kept(p))
    def fails(old):  # what is to be tried cannot work
        with place('fails' + str(old), '--ctx', '100000', pack='talks', text='model=m.mkp\nram=1\nthreads=1\n', **({'keeper': 'old'} if old else {})) as p:
            what = 'limits: ' + ('under a keeper from before, ' if old else ''); t = threading.Thread(target=lambda: p.talk(text='one', options={'max_tokens': 1e6, 'temperature': 0, 'effort': 'high', 'max_thoughts': 1e6})); t.start(); id = p.wait(lambda s: s['answering'])['answering']; a = wish(p, ram=1.5, threads=None); time.sleep(0.7); s = p.status()
            check(s['answering'] == id and s['limits']['step'] == 'waiting' and values(s) == (1, 1) and wish(p, ram=2)[0] == 400, what + 'an answer that is being written ends first', [a, s]); now = kept(p); open(p.path('settings.txt'), 'w').write(now.replace('new-ram=1.5', 'new-ram=0.01')); p.ask('POST', '/api/stop', {'chat': id}); t.join()
            s = p.wait(lambda s: 'why' in s['limits']); check('new-ram=1.5' in now and values(s) == (1, 1) and '元の値に戻しました' in s['limits']['why'] and '0.01GB' in s['limits']['why'] and lines(p) == {'model=m.mkp', 'ram=1', 'threads=1', ''}, what + 'what does not start is taken back, and it says so', [s, kept(p), p.said()]); check('why' not in s['update'], what + 'and no new version is blamed', s['update'])
            m = json.loads(p.ask('GET', '/api/chats/' + id)[1])['messages']; check(len(m) == 2 and m[1].get('stopped'), what + 'the answer is there', m); wish(p, ram=1.5); s = p.wait(lambda s: s['limits']['ram']['now'] == 1.5); check('why' not in s['limits'] and 'ram=1.5' in lines(p), what + 'then one that works', s['limits']); p.settled(); check(p.clean(*([('previous', '1.0.0')] if old else [])), what + 'nothing is left', p.files())
    fails(False); fails(True)
    with place('given', '--ram', '1') as p:
        a = wish(p, ram=2); s = p.status()['limits']; check(a[0] == 400 and '--ram' in told(a) and s['ram']['given'] and 'given' not in s['threads'] and wish(p, threads=1)[0] == 200 and p.wait(lambda s: s['threads'] == 1), 'limits: what the command line gives holds, and it says so', [a, s])
    with place('told', '--spare', 'on') as p: a = wish(p, spare=False); s = p.status()['limits']['spare']; check(a[0] == 400 and '--spare' in told(a) and s['on'] and s['given'], 'spare: what the command line gives holds', [a, s])
    with place('alone', '--update', 'off') as p:
        a = json.loads(wish(p, ram=0.8)[1]); check(a['step'] == 'later' and values(p.status())[0] == a['ram']['usual'], 'limits: with nobody to start it again it is told to be for the next time', a); p.end(); p.start('--update', 'off'); check(values(p.status())[0] == 0.8 and lines(p) == {*mine.split('\n'), 'ram=0.8'}, 'limits: which has it', [p.status()['limits'], kept(p)])
        got = []
        for _ in range(10): p.end(); open(p.path('settings.txt'), 'w').write(mine + 'new-ram=0.8\n'); p.start('--update', 'off'); got.append(lines(p) == {*mine.split('\n'), 'ram=0.8'})  # the clean-up at the start leaves alone what is just being written
        check(all(got), 'limits: at every start', [got, p.said()])

class Store(http.server.ThreadingHTTPServer):  # the model hub, with a small model and what it sees pictures with
    daemon_threads = True
    def __init__(s, model, eyes): super().__init__(('127.0.0.1', 0), Store.Ask); s.has = {'m/small.gguf': model, 'eyes.gguf': eyes}; s.slow = 0; s.cut = 0; s.gone = False; s.late = 'eyes.gguf'; s.asked = []; s.at = f'http://127.0.0.1:{s.server_port}'; s.wants = {n: (len(b), hashlib.sha256(b).hexdigest()) for n, b in s.has.items()}; threading.Thread(target=s.serve_forever, daemon=True).start()
    def env(s): return {'HF_ENDPOINT': s.at, 'MK_STANDARD': ' '.join(['some/tiny', 'c0ffee'] + [str(x) for n in ('m/small.gguf', 'eyes.gguf') for x in (n, *s.wants[n])])}
    class Ask(http.server.BaseHTTPRequestHandler):
        def log_message(s, *a): pass
        def do_GET(s):
            r = s.server; name = s.path.split('/resolve/c0ffee/')[-1]; body = r.has.get(name); ask = s.headers.get('Range'); r.asked.append((name, ask))
            if r.gone: s.close_connection = True; return  # as if there were no way there
            if body is None: s.send_response(404); s.send_header('Content-Length', 0); s.end_headers(); return
            a, z = (ask or 'bytes=0-').split('=')[1].split('-'); a, z = int(a), min(len(body), int(z or len(body)) + 1); s.send_response(206 if ask else 200); s.send_header('Content-Length', z - a); s.send_header('Content-Range', f'bytes {a}-{z - 1}/{len(body)}') if ask else None; s.end_headers()
            if name == r.late and r.cut: z = a + r.cut; r.cut = 0  # the connection breaks
            for i in range(a, z, 1 << 16):
                if r.gone: s.close_connection = True; return
                try: s.wfile.write(body[i:min(z, i + (1 << 16))])
                except OSError: return
                time.sleep(r.slow if name == r.late else 0)

def takes(p):  # a new installation: the page takes the standard model
    a = p.ask('POST', '/api/models', {'load': 'small'}); assert p.status()['none'] and a[0] == 200, [a, p.said()]
    p.wait(lambda s: not s.get('none') and not s.get('preparing')); return p
def seeing(d):  # the file with which the model sees pictures: with a new installation, and fetched from the page
    eyes = os.path.join(d, 'eyes.gguf'); subprocess.run([sys.executable, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'tiny', 'make_tiny_vision.py'), eyes], check=True); eyes = open(eyes, 'rb').read(); model = open(PACKS['talks'][:-4] + '.gguf', 'rb').read(); hub = Store(model, eyes); r = Releases(); there = lambda p, n='vision.gguf': os.path.exists(p.path('models', n)) and open(p.path('models', n), 'rb').read() == eyes
    def place(name, *more, hub=hub, new=False):
        p = Place(os.path.join(d, name), r, pack='tiny'); p.free = True; p.env = hub.env()
        if not new: os.makedirs(p.path('models')); shutil.copy(PACKS['talks'], p.path('models', 'small.mkp')); shutil.copy(PACKS['talks'][:-4] + '.gguf', p.path('models')); open(p.path('settings.txt'), 'w').write('model=models/small.mkp\nram=1\n')
        else: os.remove(p.path('settings.txt')); os.remove(p.path('m.mkp'))
        p.start('--ctx', '65536', *more); p.me = json.loads(p.ask('POST', '/api/enter', {'code': re.search(r'#code=(\w+)', p.said())[1]})[1])['secret']; return takes(p) if new else p
    load = lambda p, on=True: p.ask('POST', '/api/eyes', {'load': on}); step = lambda s: s.get('eyes', {}).get('step')
    with place('neu', new=True) as p: s = p.status(); check(there(p) and s['images'] and 'eyes' not in s and sorted(os.listdir(p.path('models')))[-1] == 'vision.gguf', 'seeing: a new installation has it', [s, p.said(), os.listdir(p.path('models'))])
    bare = Store(model, eyes); del bare.has['eyes.gguf']
    with place('ohne', new=True, hub=bare) as p: s = p.status(); check(not there(p) and not s['images'] and step(s) == 'offered' and p.talk(text='one')[-1]['type'] == 'done', 'seeing: without that file the chat starts all the same', [s, p.said()])
    hub.slow = 0.03; hub.asked.clear()
    with place('alt') as p:
        s = p.status(); check(not s['images'] and s['eyes'] == {'step': 'offered', 'size': len(eyes)}, 'seeing: it is offered to who has the model without it', s); me = p.me; p.me = '2' * 64; got = [load(p)[0], 'eyes' in p.status()]; p.me = me
        got += [p.ask('POST', '/api/eyes', {'load': True}, h)[0] for h in ({'X-Relay': '1'}, {'X-Forwarded-For': '1.2.3.4'}, {'Origin': 'http://evil.example'}, {'Sec-Fetch-Site': 'cross-site'})] + [p.ask('POST', '/api/eyes', x)[0] for x in ({}, {'load': 1})]; check(got == [403, False, 403, 403, 403, 403, 400, 400] and not hub.asked, 'seeing: a visitor, another site and what comes through a relay do not fetch it', [got, hub.asked])
        a = load(p); s = p.wait(lambda s: s['eyes'].get('done', 0) > 0.2); check(a[0] == 200 and s['eyes']['step'] == 'loading' and s['eyes']['done'] < 1, 'seeing: says how far it is', [a, s]); load(p, False); s = p.wait(lambda s: step(s) == 'offered'); part = os.path.getsize(p.path('models', 'vision.gguf.part')); check('why' not in s['eyes'] and 0 < part < len(eyes) and not there(p), 'seeing: can be stopped', [s, part])
        hub.cut = 1 << 18; hub.slow = 0; n = len(hub.asked); said = p.talk(text='one', options={'max_tokens': 8, 'temperature': 0}); id = said[0]['id']; chat = p.ask('GET', '/api/chats/' + id)[1]; load(p); s = p.wait(lambda s: s['images']); more = [x for _, x in hub.asked[n:]]
        check(there(p) and 'eyes' not in s and p.p.poll() is None and len(more) >= 2 and more[0] == f'bytes={part}-' and p.ask('GET', '/api/chats/' + id)[1] == chat, 'seeing: goes on from there, also after a break, and then sees with the same conversations', [s, more, part]); check(not there(p, 'vision.gguf.part') and not os.path.exists(p.path('models', 'vision.gguf.part')), 'seeing: nothing is left')
        a = p.ask('POST', '/api/limits', {'ram': p.status()['limits']['ram']['least']}); s = p.wait(lambda s: s['limits']['ram']['now'] == s['limits']['ram']['least'] or 'why' in s['limits']); check(a[0] == 200 and (s['images'] or step(s) == 'unfit'), 'seeing: with the least memory, too, or it says why not', [a, s])
        eye = lambda: next(m for m in json.loads(p.ask('GET', '/api/models')[1])['list'] if m['id'] == 'eyes'); m = eye(); a = p.ask('POST', '/api/models', {'delete': 'eyes'}); s = p.wait(lambda s: not s['images'] and not there(p)); check(a[0] == 200 and m['whole'] and m['there'] == len(eyes) and p.talk(text='one', chat=id)[-1]['type'] == 'done', 'seeing: that file can be deleted', [m, a, s])
        p.ask('POST', '/api/models', {'load': 'eyes'}); s = p.wait(lambda s: s['images']); check(there(p) and eye()['whole'], 'seeing: and loaded again', s)
    wrong = Store(model, eyes); wrong.has['eyes.gguf'] = bytes(len(eyes))
    with place('falsch', hub=wrong) as p: load(p); s = p.wait(lambda s: 'why' in s['eyes']); check(step(s) == 'offered' and '2回とも' in s['eyes']['why'] and not [x for x in os.listdir(p.path('models')) if x.startswith('vision')] and p.p.poll() is None, 'seeing: a wrong one is not used', [s, os.listdir(p.path('models'))])
    with place('allein', '--update', 'off') as p: load(p); s = p.wait(lambda s: step(s) == 'later'); p.end(); p.start('--ctx', '65536', '--update', 'off'); check(there(p) and p.status()['images'], 'seeing: with nobody to start it again, from the next start on', s)
    with place('kaputt', '--update', 'off') as p: p.end(); open(p.path('models', 'vision.gguf'), 'wb').write(b'no'); p.start('--ctx', '65536', '--update', 'off'); s = p.status(); check(not s['images'] and step(s) == 'unfit' and s['eyes']['why'] and load(p)[0] == 400, 'seeing: one that cannot be used does not keep the chat from starting', [s, p.said()])

FAKE = json.dumps({'cards': [{'name': 'llvmpipe', 'kind': 4, 'memory': 9e9, 'free': 9e9}, {'name': '試験のGPU', 'kind': 2, 'memory': 8e9, 'free': 7e9}], 'why': ''})
def carded(d):  # the graphics card. What is told of one needs none; the rest runs with a program that acts as one, if there is such a driver
    r = Releases(); kept = lambda p: open(p.path('settings.txt')).read(); mine = '# von mir\nmodel=m.mkp\n'; get = lambda p: json.loads(p.ask('GET', '/api/limits')[1]); wish = lambda p, **x: p.ask('POST', '/api/limits', x); told = lambda a: json.loads(a[1]).get('error', '')
    def place(name, *more, text=mine, pack='tiny', env={}):
        p = Place(os.path.join(d, name), r, pack=pack); p.free = True; p.env = env; open(p.path('settings.txt'), 'w').write(text); p.start(*more); p.me = json.loads(p.ask('POST', '/api/enter', {'code': re.search(r'#code=(\w+)', p.said())[1]})[1])['secret']; return p
    none = {'MK_CARDS': json.dumps({'cards': [], 'why': 'no Vulkan driver is installed'})}
    for name, cards, why in (('kein', none['MK_CARDS'], 'ドライバー'), ('nur Programm', json.dumps({'cards': json.loads(FAKE)['cards'][:1], 'why': ''}), 'ドライバー'), ('im Prozessor', json.dumps({'cards': [{'name': 'x', 'kind': 1, 'memory': 9e9, 'free': 9e9}], 'why': ''}), 'CPUに入っている'), ('voll', json.dumps({'cards': [{'name': 'x', 'kind': 2, 'memory': 8e9, 'free': 3e8}], 'why': ''}), '空き0.3GB'), ('bricht', 'breaks', 'ドライバーが正しく動いていません' if windows else 'Ubuntu 24.04')):
        with place(name, env={'MK_CARDS': cards}) as p: first = p.status()['limits']['gpu']; g = get(p)['gpu']; a = wish(p, gpu=True); check(first['on'] is False and not g['ready'] and why in g['why'] and a[0] == 400 and told(a) == g['why'] and kept(p) == mine and p.p.poll() is None, f'card: {name}: says why there is none', [first, g, a])
    with place('da', env={'MK_CARDS': FAKE}) as p:
        g = get(p)['gpu']; check(g == {'on': False, 'ready': True, 'compared': False, 'name': '試験のGPU', 'memory': 8, 'free': 7, 'least': 0.5, 'most': 8, 'usual': 5.6, 'now': 5.6, 'used': 0}, 'card: the one with memory of its own, off at first', g)
        got = [wish(p, gpu=x) for x in ('on', '4', 0, 0.2, -1, 9, 7.5, [], {})]; check(all(x[0] == 400 and told(x) for x in got) and kept(p) == mine, 'card: letters and numbers out of range are refused', got); me = p.me; p.me = '2' * 64; got = [wish(p, gpu=True)[0], p.ask('GET', '/api/limits')[0], 'limits' in p.status()]; p.me = me; got += [p.ask('POST', '/api/limits', {'gpu': True}, h)[0] for h in ({'X-Relay': '1'}, {'Origin': 'http://evil.example'})]; check(got == [403, 403, False, 403, 403] and kept(p) == mine, 'card: nobody else sees or changes it', got)
        n = p.status()['limits']; a = json.loads(wish(p, gpu=4)[1]); s = p.wait(lambda s: 'why' in s['limits']); check(a['step'] == 'waiting' and not s['limits']['gpu']['on'] and 'GPUを使わずに始めました' in s['limits']['why'] and kept(p) == mine and s['limits']['ram'] == n['ram'] and p.talk(text='one')[-1]['type'] == 'done', 'card: if it cannot be opened, the chat starts without and says so', [a, s, kept(p)])
    with place('stürzt', env={'MK_CARDS': FAKE, 'MK_CARD_BREAKS': 'opens'}) as p:
        wish(p, gpu=True); s = p.wait(lambda s: 'why' in s['limits']); check(not s['limits']['gpu']['on'] and 'GPU)では始められなかったので' in s['limits']['why'] and kept(p) == mine, 'card: a driver that ends the program: it starts again without', [s, kept(p)])
        p.end(); open(p.path('settings.txt'), 'w').write(mine + 'gpu=2.0\ngpu-good=2\nram=1\n'); p.start(wait=False); p.p.wait(30); was = kept(p); p.start(); s = p.status(); check('tried-gpu=2.0' in was and not s['limits']['gpu']['on'] and 'GPUを使わずに始めました' in s['limits']['why'] and set(kept(p).split('\n')) == set((mine + 'ram=1\n').split('\n')), 'card: also when that comes later', [was, s, kept(p)]); p.end(); p.start(); check('why' not in p.status()['limits'], 'card: which is told once')
    out = subprocess.run([os.path.abspath(sys.argv[1]), 'cards'], capture_output=True, encoding='utf-8').stdout; soft = [i for i, c in enumerate(json.loads(out)['cards']) if c['kind'] == 4]
    if not soft: print('left   card: no driver that acts as one, so nothing was computed on it'); return
    how = ('--gpu-card', str(soft[0]), '--ctx', '8192'); ask = lambda p, n=24, **x: p.talk(text='one two three', options={'max_tokens': n, 'temperature': 0, **x}); text = lambda a: ''.join(x.get('delta') or '' for x in a if x['type'] in ('text', 'think'))
    with place('rechnet', *how, text=mine + 'ram=1\n') as p:
        g = get(p)['gpu']; before = ask(p); id = before[0]['id']; chat = p.ask('GET', '/api/chats/' + id)[1]; a = json.loads(wish(p, gpu=True)[1]); s = p.wait(lambda s: s['limits']['gpu']['on']); l = s['limits']; check(g['ready'] and a['step'] == 'waiting' and l['gpu']['used'] > 0 and l['gpu']['name'] == g['name'] and 'why' not in l and set(kept(p).split('\n')) == set((mine + 'ram=1\ngpu=on\n').split('\n')), 'card: computes after a new start', [g, a, l, kept(p), p.said()])
        after = ask(p); check(p.ask('GET', '/api/chats/' + id)[1] == chat and after[-1]['type'] == 'done' and len(text(after)) > 0, 'card: the conversations are there, and it answers', after[-1]); print('note   card: the greedy answer is', 'the same' if text(after) == text(before) else 'another one'); load = json.loads(p.ask('GET', '/api/load')[1]); check(load['limits']['gpu']['on'] and load['limits']['gpu']['used'] > 0, 'card: the page of the load has it', load.get('limits'))
        p.end(); open(p.path('settings.txt'), 'a').write('gpu-good=2\n'); p.start(*how); check(p.status()['limits']['gpu']['on'], 'card: and after the next start'); wish(p, gpu=1); s = p.wait(lambda s: abs(s['limits']['gpu'].get('now', 0) - 1) < 0.01 and s['limits']['gpu']['on']); check('gpu=1.0' in kept(p), 'card: with another share of its memory', kept(p)); wish(p, gpu=None); s = p.wait(lambda s: not s['limits']['gpu']['on']); check(kept(p) == mine + 'ram=1\n' and 'why' not in s['limits'], 'card: and off again', [s['limits'], kept(p)])
    f = os.path.join(d, 'jetzt')
    def halfway(p, f, **q):  # what is told of an answer under which the card fails: f appears once it has begun
        c = http.client.HTTPConnection('127.0.0.1', p.port, timeout=60); c.request('POST', '/api/send', json.dumps(q), {'X-Secret': p.me, 'Content-Type': 'application/json'}); r = c.getresponse(); got = []
        while line := r.readline():
            if line.startswith(b'data: '): got.append(json.loads(line[6:]))
            if len(text(got)) > 40 and not os.path.exists(f): open(f, 'w').close()
        c.close(); return got
    for pack in ('talks', 'words', 'many'):  # it fails while the model thinks, while it writes, and with one whose words come from all it has read; one arithmetic for all, so that they can be compared
        said = {}; most = 400 if pack == 'talks' else 120; long = {'max_tokens': most, 'temperature': 0, 'effort': 'high' if pack == 'talks' else 'off'}
        for on in ('', 'gpu=on\ngpu-good=2\n'):
            with place(pack + on[:3], *how, text=mine + 'ram=1\n' + on, pack=pack, env={'MK_CARD_BREAKS': f, 'MK_ISA': 'card'}) as p:
                id = p.talk(text='one two three', options=long)[0]['id']; q = dict(chat=id, text='four five', options=long)
                if not on: p.talk(**q)
                else:
                    was = p.status()['limits']['gpu']['on']; a = halfway(p, f, **q); os.remove(f); s = p.wait(lambda s: not s['limits']['gpu']['on']); begun = text(a); ask_on = a[-1].get('ask', {})
                    check(was and a[-1]['type'] == 'again' and ask_on.get('more') in (True, pack != 'many') and 'GPUを使わずに始め直しました' in s['limits']['why'], f'card: it fails under an answer ({pack}): a new start without', [a[-1], s])
                    left = json.loads(p.ask('GET', '/api/chats/' + id)[1])['messages'][-1]; check(not ask_on['more'] or (left.get('more') is True and left['think'] + left['text'] == begun), 'card: with all that was written', [left, begun])
                    b = p.talk(**ask_on | {'options': long | {'max_tokens': most - (left['tokens'] if ask_on['more'] else 0)}}); check(b[-1]['type'] == 'done' and text(b).startswith(begun) and len(text(b)) > len(begun), 'card: the answer goes on there', [b[-1], begun, text(b)])
                p.talk(chat=id, text='six'); p.talk(text='seven eight', options=long); said[on] = [[(m['role'], m.get('think'), m['text'], m.get('tokens')) for m in json.loads(p.ask('GET', '/api/chats/' + c['id'])[1])['messages']] for c in sorted(json.loads(p.ask('GET', '/api/chats')[1]), key=lambda c: c['id'])]
        check(said[''] == said['gpu=on\ngpu-good=2\n'], 'card: the same words as without, in that answer and in what follows', said)
    with place('fällt aus', *how, text=mine + 'ram=1\ngpu=on\ngpu-good=2\n', env={'MK_CARD_BREAKS': f}) as p:
        on = p.status()['limits']['gpu']['on']; open(f, 'w').close(); time.sleep(0.3); a = ask(p); os.remove(f); s = p.wait(lambda s: not s['limits']['gpu']['on']); check(on and a[-1]['type'] == 'again' and not a[-1]['ask']['more'] and p.talk(**a[-1]['ask'])[-1]['type'] == 'done' and 'GPUでエラーが起きました' in s['limits']['why'] and kept(p) == mine + 'ram=1\n' and p.p.poll() is None and ask(p)[-1]['type'] == 'done', 'card: an error while it computes: goes on without, and says so', [a, s, kept(p)])
    for name, before, slow in (('langsam', '99999', True), ('schnell', '0.01', False)):
        with place(name, *how, text=mine + f'ram=1\ngpu=on\ngpu-before={before}\n', pack='talks') as p:
            n = 0
            while n < 8 and 'gpu-before' in kept(p): ask(p, 100, effort='high'); n += 1
            if slow: s = p.wait(lambda s: not s['limits']['gpu']['on']); check('遅くなりました' in s['limits']['why'] and kept(p) == mine + 'ram=1\n' and n > 1, 'card: slower than without: goes on without, and says so', [n, s, kept(p)])
            else: s = p.status(); check(s['limits']['gpu']['on'] and 'why' not in s['limits'] and set(kept(p).split('\n')) == set((mine + 'ram=1\ngpu=on\ngpu-good=2\n').split('\n')), 'card: not slower: it stays', [n, s, kept(p)])
    long = 'one two three four ' * 60
    for name, before, slow in (('liest langsam', '99999', True), ('liest schnell', '0.01', False)):
        with place(name, *how, text=mine + f'ram=1\ngpu=on\ngpu-good=2\ngpu-read={" ".join([before] * 5)}\n', pack='talks') as p:
            n = 0; ask(p, 100, effort='high'); ask(p, 100, effort='high')
            while n < 12 and 'gpu-read' in kept(p): p.talk(text=long, options={'max_tokens': 8, 'temperature': 0}); n += 1
            if slow: s = p.wait(lambda s: not s['limits']['gpu']['on']); check('長い文章を読む時間' in s['limits']['why'] and kept(p) == mine + 'ram=1\n' and n > 1, 'card: slower where long texts are read: goes on without, and says so', [n, s, kept(p)])
            else: s = p.status(); check(s['limits']['gpu']['on'] and 'why' not in s['limits'] and n > 1 and set(kept(p).split('\n')) == set((mine + 'ram=1\ngpu=on\ngpu-good=2\n').split('\n')), 'card: long texts are not read slower: it stays', [n, s, kept(p)])
    # As people meet it: switched on before anything was measured, or on since a version that did less there. The program that acts as a card is slower than the processor.
    for name, more in (('gleich an', ''), ('war schon an', 'gpu=on\n')):
        with place(name, *how, text=mine + 'ram=1\n' + more, pack='talks') as p:
            seen = []; look = lambda s: seen.append((s['limits']['gpu']['on'], n, s['limits'].get('why', ''))) if not seen or seen[-1][0] != s['limits']['gpu']['on'] else None; n = 0
            if not more: wish(p, gpu=True); p.wait(lambda s: s['limits']['gpu']['on'])
            look(p.status())
            while n < 24 and 'gpu' in kept(p):
                ask(p, 100, effort='high'); n += 1; s = p.wait(lambda s: s['limits'].get('step') != 'waiting'); look(s)
            s = p.wait(lambda s: not s['limits']['gpu']['on']); look(s); print('note  ', name, seen); p.end(); p.start(*how); again = p.status()['limits']['gpu']['on']
            check([x[0] for x in seen] == ([True] if not more else []) + [False, True, False] and '測っています' in seen[-3][2] and '遅くなりました' in seen[-1][2] and kept(p) == mine + 'ram=1\n' and not again, f'card: {name}: measured without it, compared, left, and it stays so', [seen, kept(p), again])
    with place('misst', *how, text=mine + 'ram=1\n', pack='talks') as p:
        for _ in range(3): ask(p, 100, effort='high')
        p.talk(text=long, options={'max_tokens': 8, 'temperature': 0})
        c = get(p)['gpu']['compared']; wish(p, gpu=True); p.wait(lambda s: s['limits']['gpu']['on']); check(c and re.search(r'^gpu-before=[0-9.]+$', kept(p), re.M) and re.search(r'^gpu-read=[0-9.]+( [0-9.]+){4}$', kept(p), re.M) and re.search(r'^gpu-read=.* [1-9]', kept(p), re.M), 'card: how fast it wrote and read without is kept until it has been compared', [c, kept(p)])
    with place('befohlen', *how, '--gpu', 'on', '--ram', '1') as p: g = p.status()['limits']['gpu']; a = wish(p, gpu=False); check(g['on'] and g['given'] and a[0] == 400 and '--gpu' in told(a) and kept(p).startswith(mine) and 'tried' not in kept(p), 'card: what the command line gives holds', [g, a, kept(p)])

def failing(d):  # the card fails within a list, at the beginning of a pass, in its middle and in a later one, while the model reads and while it writes; the answer goes on without it, with the same words
    if windows: print('left   failing: there the driver lies in the folder of the system'); return
    out = subprocess.run([os.path.abspath(sys.argv[1]), 'cards'], capture_output=True, encoding='utf-8').stdout; soft = [i for i, c in enumerate(json.loads(out)['cards']) if c['kind'] == 4]
    if not soft: print('left   failing: no driver that acts as a card'); return
    ctypes.CDLL('libvulkan.so.1'); real = next(l.split()[-1] for l in open('/proc/self/maps') if 'libvulkan.so' in l); made = os.path.join(d, 'made'); os.mkdir(made)
    subprocess.run(['c++', '-shared', '-fPIC', '-o', os.path.join(made, 'libvulkan.so.1'), os.path.join(os.path.dirname(os.path.abspath(__file__)), 'failing.cpp'), '-ldl'], check=True)
    r = Releases(); mine = 'model=m.mkp\nram=1\n'; text = lambda a: ''.join(x.get('delta') or '' for x in a if x['type'] in ('text', 'think'))
    def one(pack, reads, k):  # k: which list; 0: none, and no card
        name = f'{pack}, {"reading" if reads else "writing"}, {k}'; f = os.path.join(d, name + ' now'); most = 60; long = {'max_tokens': most, 'temperature': 0, 'effort': 'high' if pack == 'talks' else 'off'}
        p = Place(os.path.join(d, name), r, pack=pack); p.free = True; p.env = {'MK_ISA': 'card'} | ({'LD_LIBRARY_PATH': made, 'DRIVER': real, 'FAILS': f} if k else {}); open(p.path('settings.txt'), 'w').write(mine + ('gpu=on\ngpu-good=2\n' if k else ''))
        with p.start('--gpu-card', str(soft[0]), '--ctx', '8192'):
            p.me = json.loads(p.ask('POST', '/api/enter', {'code': re.search(r'#code=(\w+)', p.said())[1]})[1])['secret']; id = p.talk(text='one two three', options=long)[0]['id']; q = dict(chat=id, text='four five ' * (40 if reads else 1), options=long); begun = ''
            if not k: p.talk(**q)
            else:
                was = p.status()['limits']['gpu']['on']; now = lambda: (open(f + '-', 'w').write(str(k)), os.replace(f + '-', f)); a = []
                if reads: now()
                c = http.client.HTTPConnection('127.0.0.1', p.port, timeout=60); c.request('POST', '/api/send', json.dumps(q), {'X-Secret': p.me, 'Content-Type': 'application/json'}); got = c.getresponse()
                while line := got.readline():
                    if line.startswith(b'data: '): a.append(json.loads(line[6:]))
                    if len(text(a)) > 20 and not os.path.exists(f): now()
                c.close(); begun = text(a); s = p.wait(lambda s: not s['limits']['gpu']['on']); ask_on = a[-1].get('ask', {})
                if not check(was and a[-1]['type'] == 'again' and 'GPUを使わずに始め直しました' in s['limits']['why'] and (not reads or not begun), f'failing: {name}: a new start without the card', [a[-1], s, p.said()]): return
                had = json.loads(p.ask('GET', '/api/chats/' + id)[1])['messages'][-1].get('tokens', 0) if ask_on['more'] else 0; b = p.talk(**ask_on | {'options': long | {'max_tokens': most - had}}); check(b[-1]['type'] == 'done' and len(text(b)) > len(begun), f'failing: {name}: the answer goes on', [b[-1], begun, text(b)])
            p.talk(chat=id, text='six'); return [(m['role'], m.get('think'), m['text'], m.get('tokens')) for m in json.loads(p.ask('GET', '/api/chats/' + id)[1])['messages']]
    kinds = [(x, y) for x in ('talks', 'words', 'many') for y in (True, False)]; want = dict(zip(kinds, at_once([lambda x=x: one(*x, 0) for x in kinds])))
    for x, k, got in at_once([lambda x=x, k=k: (x, k, one(*x, k)) for x in kinds for k in (1, 3, 8)]): check(got == want[x], f'failing: {x[0]}, {"reading" if x[1] else "writing"}, list {k}: the same words as without a card, in that answer and in the next', [got, want[x]])

def sizes(d, owned=False):  # the standard model in two sizes, here two tiny ones that say other words: from one to the other and back
    small, big = (open(PACKS[x][:-4] + '.gguf', 'rb').read() for x in ('talks', 'words')); BIG = 'Q8/big.gguf'; r = Releases(); how = '--ctx', '8192'; MINE = {'mine.gguf': b'mine', 'other.mkp': b'other', 'big.txt': b'text'}
    class Two(Store):
        def __init__(s, data=big, said=None): super().__init__(small, b''); s.has[BIG] = data; s.wants[BIG] = len(data), hashlib.sha256(said or data).hexdigest(); s.late = BIG
        def env(s): return super().env() | {'MK_STANDARD8': ' '.join(['some/tiny', 'c0ffee', BIG, *map(str, s.wants[BIG]), 'eyes.gguf', '0', 'x'])}
    first = Place(os.path.join(d, 'erst'), r); os.remove(first.path('settings.txt')); os.remove(first.path('m.mkp')); first.free = True; first.env = Two().env()
    with first.start(*how): first.me = json.loads(first.ask('POST', '/api/enter', {'code': re.search(r'#code=(\w+)', first.said())[1]})[1])['secret']; takes(first); begun = {n: open(first.path('models', n), 'rb').read() for n in os.listdir(first.path('models'))}; settings = open(first.path('settings.txt')).read()  # as a new installation leaves it
    if not check(set(begun) == {'small.mkp', 'small.gguf'} and 'model=' in settings, 'sizes: a new installation', [list(begun), settings]): return
    def lay(name, hub, more='', **env):
        p = Place(os.path.join(d, name), r); os.remove(p.path('m.mkp')); p.free = True; p.env = hub.env() | env; os.makedirs(p.path('models')); [open(p.path('models', n), 'wb').write(b) for n, b in (begun | MINE).items()]; open(p.path('settings.txt'), 'w').write(settings + 'ram=1\n' + more); return p
    def go(p, *more): p.start(*how, *more); p.me = json.loads(p.ask('POST', '/api/enter', {'code': re.search(r'#code=(\w+)', p.said())[1]})[1])['secret']; return p
    want = lambda p, **x: p.ask('POST', '/api/model', x or {'load': True}); of = lambda s: s.get('other') or {}; step = lambda s: of(s).get('step'); kept = lambda p: [l for l in open(p.path('settings.txt')).read().split() if re.match('model[-=]', l)]; there = lambda p: set(os.listdir(p.path('models'))) - set(MINE)
    say = lambda p, text='one two', n=16, **q: p.talk(text=text, options={'max_tokens': n, 'temperature': 0}, **q); words = lambda a: ''.join(x.get('delta') or '' for x in a if x['type'] in ('text', 'think')); is_small = lambda a: a[-1]['type'] == 'done' and 'tick' in words(a); is_big = lambda a: a[-1]['type'] == 'done' and bool(re.search(r'w\d+ w\d+', words(a)))
    ours = lambda p: all(open(p.path('models', n), 'rb').read() == b for n, b in MINE.items()); same = lambda p: all(os.path.exists(p.path('models', n)) and open(p.path('models', n), 'rb').read() == b for n, b in begun.items()); SMALL, LARGE = {'small.mkp', 'small.gguf'}, {'big.mkp', 'big.gguf'}
    def whole():
        hub = Two(); hub.slow = 0.02
        with lay('ganz', hub) as p:
            go(p); s = p.status(); m = of(s); a = say(p); id = a[0]['id']; check(is_small(a) and m['now'] == 0 and m['sizes'] == [len(small), len(big)] and m['step'] == 'offered' and not m['have'] and not {'missing', 'why', 'old'} & set(m), 'sizes: the other one is offered', [m, words(a)])
            me = p.me; p.me = '2' * 64; got = [want(p)[0], 'other' in p.status()]; p.me = me; got += [p.ask('POST', '/api/model', {'load': True}, h)[0] for h in ({'X-Relay': '1'}, {'X-Forwarded-For': '1.2.3.4'}, {'Origin': 'http://evil.example'}, {'Sec-Fetch-Site': 'cross-site'})] + [p.ask('POST', '/api/model', x)[0] for x in ({}, {'load': 1})]; check(got == [403, False, 403, 403, 403, 403, 400, 400] and not hub.asked, 'sizes: a visitor, another site and what comes through a relay begin nothing', [got, hub.asked])
            for _ in range(50):  # not while the answer is still being put on the disk
                if 'reads' in (m := json.loads(want(p, measure=True)[1])): break
                time.sleep(0.2)
            check(m.get('reads', 0) > 1e6 and all(abs(a - 1 / (r / m['reads'] + w)) < 0.01 for a, r, w in zip(m['pace'], (64e6, 380e6), (0.06, 0.07), strict=True)) and m['step'] == 'offered' and of(p.status()).get('pace') == m['pace'], 'sizes: how fast it would be here', m)
            want(p); s = p.wait(lambda s: of(s).get('done', 0) > 0.2 or of(s).get('now')); b = say(p, 'three', chat=id); check(step(s) == 'loading' and is_small(b), 'sizes: meanwhile the chat goes on', [of(s), b[-1]]); want(p, load=False); s = p.wait(lambda s: step(s) == 'offered'); n = len(hub.asked); time.sleep(0.5)
            check('why' not in of(s) and 0 < of(s)['have'] < len(big) and same(p) and len(hub.asked) == n, 'sizes: can be stopped', [of(s), kept(p)]); hub.cut = 1 << 18; want(p); p.wait(lambda s: of(s).get('done', 0) > 0.5); p.p.kill(); p.gone(); check(same(p) and 'model-load=big' in kept(p), 'sizes: the program is killed while it loads', kept(p))
            n = len(hub.asked); go(p); p.wait(lambda s: step(s) in ('loading', 'checking', 'waiting') or of(s).get('now')); s = p.wait(lambda s: of(s).get('now') == 1); more = sum(int(z) - int(a) + 1 for _, x in hub.asked[n:] if x for a, z in [x.split('=')[1].split('-')] if z); check(more < 0.8 * len(big), 'sizes: the next start goes on by itself where it was', [more, len(big), hub.asked[n:]])
            check(of(s).get('old') is True and SMALL | LARGE <= there(p) and same(p), 'sizes: it runs, and the one before is still there', [of(s), there(p)]); c = say(p, 'four', chat=id); s = p.wait(lambda s: 'old' not in of(s)); check(is_big(c) and there(p) == LARGE and ours(p) and sorted(kept(p)) == sorted(['model-self=0'] + [l.replace('small', 'big') for l in settings.split() if l.startswith('model=')]), 'sizes: the same conversation goes on with it, and only the one before is deleted', [words(c), there(p), kept(p)])
            old = p.ask('GET', '/api/chats/' + id)[1]; want(p); p.wait(lambda s: of(s).get('now') == 0); e = say(p, 'five', chat=id); p.wait(lambda s: 'old' not in of(s)); now = json.loads(p.ask('GET', '/api/chats/' + id)[1])['messages']; check(is_small(e) and there(p) == SMALL and ours(p) and now[:len(json.loads(old)['messages'])] == json.loads(old)['messages'], 'sizes: and back, with all that was said', [words(e), there(p), kept(p)])
    def room():
        hub = Two()
        with lay('eng', hub, MK_ROOM=str(len(big) // 2)) as p: go(p); m = of(p.status()); a = want(p); check(m.get('missing', 0) > len(big) // 4 and a[0] == 400 and '足りません' in a[1].decode() and not hub.asked and same(p) and is_small(say(p)), 'sizes: too little room is told before anything is loaded', [m, a, hub.asked])
        if windows or os.geteuid(): print('left   sizes: a disk that runs full, which needs a small one'); return
        p = lay('voll', hub, MK_ROOM=str(10 ** 12)); at = p.path('models'); keep = at + '-'; shutil.copytree(at, keep); subprocess.run(['mount', '-t', 'tmpfs', '-o', f'size={sum(map(len, begun.values())) + len(big) // 2}', 'x', at], check=True)
        try:
            shutil.copytree(keep, at, dirs_exist_ok=True)
            with p: go(p); want(p); s = p.wait(lambda s: 'why' in of(s)); check(step(s) == 'offered' and same(p) and is_small(say(p)), 'sizes: the disk runs full while it loads: that is told, and the chat goes on', [of(s), there(p)]); a = want(p, drop=True); check(a[0] == 200 and there(p) == SMALL and ours(p), 'sizes: what has come can be deleted', [a, there(p)])
        finally: subprocess.run(['umount', '-l', at])
    def away():
        hub = Two(); hub.slow = 0.02
        with lay('weg', hub) as p:
            go(p); want(p); p.wait(lambda s: of(s).get('done', 0) > 0.2); hub.gone = True; time.sleep(1.5); s = p.status(); b = say(p); check(step(s) == 'loading' and is_small(b), 'sizes: the connection is gone: it waits, and the chat goes on', of(s))
            t = time.time(); want(p, load=False); s = p.wait(lambda s: step(s) == 'offered'); check(time.time() - t < 5 and of(s)['have'] > 0, 'sizes: can be stopped then, too', [time.time() - t, of(s)]); want(p); time.sleep(1); hub.gone = False; s = p.wait(lambda s: of(s).get('now') == 1); check(is_big(say(p)), 'sizes: and goes on when the connection is back', of(s))
        with lay('lange weg', hub, MK_WAITS='0.01') as p:  # until it gives up, and tries again after a while
            go(p); want(p); p.wait(lambda s: of(s).get('done', 0) > 0.2); hub.gone = True; s = p.wait(lambda s: 'つながらない' in of(s).get('why', '')); check(step(s) == 'loading' and is_small(say(p)) and 'model-load=big' in kept(p), 'sizes: without a connection for long: that is told', of(s)); hub.gone = False; s = p.wait(lambda s: of(s).get('now') == 1); check('why' not in of(s) and is_big(say(p)), 'sizes: and it goes on all the same', of(s))
    def by_itself():
        hub = Two(); hub.slow = 0.02
        with lay('von selbst', hub, MK_BY_SELF='1') as p:
            go(p); s = p.wait(lambda s: of(s).get('done', 0) > 0.2); check(of(s).get('self') is True and is_small(say(p)) and 'model-self=1' in kept(p), 'sizes: by itself: it loads without having been asked, and the chat goes on', [of(s), kept(p)]); p.p.kill(); p.gone(); go(p); s = p.wait(lambda s: of(s).get('done', 0) > 0.3); check(of(s).get('self') is True, 'sizes: by itself: goes on after a new start', of(s))
            want(p, load=False); s = p.wait(lambda s: step(s) == 'offered'); n = len(hub.asked); p.end(); go(p); time.sleep(1); s = p.status(); check(step(s) == 'offered' and 'self' not in of(s) and len(hub.asked) == n and same(p), 'sizes: by itself: stopped is stopped, also after a new start', [of(s), kept(p)])
            want(p); s = p.wait(lambda s: of(s).get('now') == 1); a = say(p); p.wait(lambda s: 'old' not in of(s)); want(p); p.wait(lambda s: of(s).get('now') == 0); b = say(p); p.wait(lambda s: 'old' not in of(s)); n = len(hub.asked); p.end(); go(p); time.sleep(1); s = p.status(); check(is_big(a) and is_small(b) and step(s) == 'offered' and len(hub.asked) == n, 'sizes: by itself: who has gone back stays there', [of(s), kept(p)])
        with lay('von selbst eng', hub, MK_BY_SELF='1', MK_ROOM=str(len(big) // 2)) as p: go(p); time.sleep(1); s = p.status(); check(step(s) == 'offered' and of(s)['missing'] > 0 and 'why' not in of(s) and not [l for l in kept(p) if 'self' in l], 'sizes: by itself: not without room, and later if there is', [of(s), kept(p)])
        with lay('von selbst falsch', Two(said=b'x'), MK_BY_SELF='1') as p: go(p); s = p.wait(lambda s: 'why' in of(s) and step(s) == 'offered'); p.end(); go(p); time.sleep(1); s = p.status(); check(step(s) == 'offered' and same(p) and is_small(say(p)), 'sizes: by itself: what has failed does not begin again', [of(s), kept(p)])
        with lay('gefragt', Two()) as p: go(p); time.sleep(1); check(step(p.status()) == 'offered' and not [l for l in kept(p) if 'self' in l], 'sizes: nothing begins by itself as long as that is off', kept(p))
    def wrong():
        with lay('falsch', Two(said=b'x')) as p: go(p); want(p); s = p.wait(lambda s: 'why' in of(s)); check(step(s) == 'offered' and not of(s)['now'] and same(p) and is_small(say(p)) and p.p.poll() is None and not any(l.startswith('model-next') for l in kept(p)), 'sizes: another file than the right one is not used', [of(s), there(p), kept(p)])
    def dies():  # at the start, and it goes back by itself
        for name, data in (('stirbt', b'no'), ('stirbt halb', None)):
            with lay(name, Two()) as p:
                go(p); id = say(p)[0]['id']; open(p.path('models', 'big.mkp'), 'wb').write(data or begun['small.mkp'][:len(begun['small.mkp']) // 2]); a = want(p); s = p.wait(lambda s: 'why' in of(s)); check(not of(s)['now'] and '始められなかった' in of(s)['why'] and same(p) and ours(p) and is_small(say(p, 'three', chat=id)) and {l for l in kept(p) if not l.startswith('model=')} == {'model-self=0', 'model-doubt=big'}, f'sizes: {name}: back to the one before', [a, of(s), kept(p), p.said()])
                want(p); s = p.wait(lambda s: of(s).get('now') == 1); check(is_big(say(p, 'four', chat=id)) and 'model-doubt=big' not in kept(p), f'sizes: {name}: wished again, the broken one is loaded anew', [of(s), kept(p)])
    def outside():  # the model lies where the person has put it
        for name, loaded in (('fremd', False), ('geholt', True)):
            with lay(name, Two()) as p:
                out = os.path.join(d, 'D ' + name, 'モデル'); os.makedirs(out); [shutil.move(p.path('models', n), out) for n in SMALL]; open(p.path('settings.txt'), 'w').write(f'ram=1\nmodel={os.path.join(out, "small.mkp")}\n' + (f'loaded-small={out}\n' if loaded else '')); go(p)
                m = of(p.status()); want(p); p.wait(lambda s: of(s).get('now') == 1); a = say(p); s = p.wait(lambda s: 'old' not in of(s)); left = set(os.listdir(out)); check(is_big(a) and bool(m.get('stays')) != loaded and left == LARGE | (set() if loaded else SMALL) and all(open(os.path.join(out, n), 'rb').read() == begun[n] for n in SMALL & left), f'sizes: outside our folder only what we have loaded goes: {name}', [m, sorted(left)])
                a = want(p, drop=True); check((a[0] == 400) != loaded and set(os.listdir(out)) == left, f'sizes: nor is it dropped: {name}', a); a = p.ask('POST', '/api/models', {'delete': 'large'}); s = p.wait(lambda s: s.get('none') or of(s).get('now') == 0); check(a[0] == 200 and set(os.listdir(out)) == left - LARGE and bool(s.get('none')) == loaded, f'sizes: what we have loaded there can be deleted: {name}', [a, sorted(os.listdir(out))])
    def falls():  # under its first answer
        with lay('fällt', Two()) as p:
            go(p); id = say(p)[0]['id']; want(p); p.wait(lambda s: of(s).get('now') == 1); p.end(); big_ = {n: open(p.path('models', n), 'rb').read() for n in LARGE}
        with lay('fällt zweimal', Two(), 'model-next=big\n') as p:
            [open(p.path('models', n), 'wb').write(b) for n, b in big_.items()]
            for time_ in (1, 2):
                go(p); check(of(p.status()).get('now') == 1, f'sizes: it is tried, start {time_}', [of(p.status()), kept(p)]); c = http.client.HTTPConnection('127.0.0.1', p.port, timeout=60); c.request('POST', '/api/send', json.dumps({'text': 'one', 'options': {'max_tokens': 4000, 'temperature': 0}}), {'X-Secret': p.me, 'Content-Type': 'application/json'}); a = c.getresponse(); [a.readline() for _ in range(9)]; p.p.kill(); p.gone(); c.close(); check(SMALL <= there(p) and same(p), 'sizes: it ends under its first answer: the one before is there', [there(p), kept(p)])
            go(p); m = of(p.status()); check(m['now'] == 0 and '2回' in m['why'] and same(p) and is_small(say(p)) and LARGE <= there(p), 'sizes: after the second time it is the one before', [m, kept(p)])
        with lay('gestoppt', Two(), 'model-next=big\n') as p:
            [open(p.path('models', n), 'wb').write(b) for n, b in big_.items()]; go(p); c = http.client.HTTPConnection('127.0.0.1', p.port, timeout=60); c.request('POST', '/api/send', json.dumps({'text': 'one', 'options': {'max_tokens': 4000, 'temperature': 0}}), {'X-Secret': p.me, 'Content-Type': 'application/json'}); a = c.getresponse(); [a.readline() for _ in range(9)]; p.ask('POST', '/api/stop', {'chat': ''}); a.read(); c.close()
            m = of(p.status()); check(m.get('old') is True and same(p), 'sizes: an answer that was stopped is no proof', [m, there(p)]); want(p); s = p.wait(lambda s: of(s).get('now') == 0); check(is_small(say(p)), 'sizes: and one can go back at once', of(s))
    # The list of them: deleting and loading again, whether it is in use or not
    lists = lambda p: json.loads(p.ask('GET', '/api/models')[1]); entry = lambda p, id: next(m for m in lists(p)['list'] if m['id'] == id); do = lambda p, **x: p.ask('POST', '/api/models', x); none = lambda s: s.get('none') is True; idle = lambda s: not s.get('job')
    def until(p, ok, seconds=60):  # the list, once it is like that; the program can be starting anew
        end = time.time() + seconds; l = None
        while time.time() < end:
            try:
                l = lists(p)
                if ok({m['id']: m for m in l['list']}, l): return l
            except (OSError, ValueError, KeyError, http.client.HTTPException): pass
            time.sleep(0.1)
        raise TimeoutError(f'the list is {l}')
    def writing(p, **q):  # an answer has begun and is long
        c = http.client.HTTPConnection('127.0.0.1', p.port, timeout=60); c.request('POST', '/api/send', json.dumps({'text': 'one', 'options': {'max_tokens': 1e6, 'temperature': 0, 'effort': 'high', 'max_thoughts': 1e6}, **q}), {'X-Secret': p.me, 'Content-Type': 'application/json'}); a = c.getresponse(); [a.readline() for _ in range(30)]; return c, a
    def used():  # the only one goes under an answer, and comes again
        hub = Two()
        with lay('weg damit', hub) as p:
            go(p); a = say(p); id = a[0]['id']; l = {m['id']: m for m in lists(p)['list']}; check(l['small']['used'] and l['small']['ours'] and l['small']['whole'] and l['small']['size'] == len(small) and l['small']['there'] >= len(small) and not l['large']['there'] and not l['large']['used'] and l['large']['size'] == len(big) and {'delete', 'again'} <= set(l['small']['can']) and 'load' in l['large']['can'] and 'delete' not in l['large']['can'], 'owned: what is there', l)
            me = p.me; p.me = '2' * 64; got = [do(p, delete='small')[0], p.ask('GET', '/api/models')[0]]; p.me = me; got += [p.ask('POST', '/api/models', {'delete': 'small'}, h)[0] for h in ({'X-Relay': '1'}, {'X-Forwarded-For': '1.2.3.4'}, {'Origin': 'http://evil.example'}, {'Sec-Fetch-Site': 'cross-site'})] + [p.ask('GET', '/api/models', None, {'X-Relay': '1'})[0]]
            bad = [do(p, **x)[0] for x in ({}, {'delete': 'nobody'}, {'delete': '../mine.gguf'}, {'delete': 'mine.gguf'}, {'delete': 1}, {'use': 'large'})]; check(got == [403] * 7 and bad == [400] * 6 and same(p) and ours(p) and p.p.poll() is None, 'owned: nobody else may, and nothing else goes', [got, bad])
            c, _ = writing(p, chat=id); late = []; t = threading.Thread(target=lambda: late.append(p.ask('POST', '/api/send', {'text': 'two', 'options': {'max_tokens': 8}}))); t.start(); time.sleep(0.1); r_ = do(p, delete='small'); s = p.wait(none); c.close(); t.join(20); check(not t.is_alive(), 'owned: a question that waits does not hang'); m = json.loads(p.ask('GET', '/api/chats/' + id)[1])['messages']; check(r_[0] == 200 and not there(p) and ours(p) and s['model'] == '', 'owned: the one in use is deleted under an answer', [r_, there(p), s])
            check(len(m) == 4 and m[1]['text'] and m[3]['role'] == 'assistant' and m[3]['stopped'] and len(m[3]['text'] + m[3]['think']) > 100, 'owned: what was said is there, also of that answer', m); got = [p.ask('POST', '/api/send', {'text': 'one', 'chat': id})[0], p.ask('GET', '/api/chats')[0], p.ask('GET', '/api/rules')[0], p.ask('GET', '/')[0], p.ask('GET', '/api/chats/' + id)[0]]; check(got == [400, 200, 200, 200, 200], 'owned: without a model one can read, not ask', got)
            p.end(); go(p); check(none(p.status()) and p.p.poll() is None, 'owned: it starts without a model, too', p.said()); do(p, load='small'); s = p.wait(lambda s: not none(s) and idle(s)); b = say(p, 'three', chat=id); now = json.loads(p.ask('GET', '/api/chats/' + id)[1])['messages']; check(is_small(b) and now[:4] == m and SMALL <= there(p) and ours(p), 'owned: loaded again, the conversation goes on', [words(b), there(p), s])
            do(p, delete='small'); p.wait(none); do(p, load='large'); p.wait(lambda s: not none(s) and idle(s)); check(is_big(say(p, 'four', chat=id)) and there(p) == LARGE, 'owned: or the other one instead', there(p))
    def both():  # the other one beside it, put to use, deleted
        hub = Two()
        with lay('beide', hub) as p:
            go(p); id = say(p)[0]['id']; do(p, load='large'); l = until(p, lambda m, l: m['large']['whole'] and not l.get('job')); check(entry(p, 'small')['used'] and not entry(p, 'large')['used'] and 'use' in entry(p, 'large')['can'] and is_small(say(p, chat=id)) and same(p) and LARGE <= there(p), 'owned: the other one is loaded and only lies there', l)
            do(p, delete='large'); l = until(p, lambda m, l: not m['large']['there']); check(is_small(say(p, chat=id)) and there(p) == SMALL and same(p) and ours(p), 'owned: the other one is deleted, the chat goes on', there(p)); do(p, load='large'); until(p, lambda m, l: m['large']['whole'] and not l.get('job'))
            do(p, use='large'); until(p, lambda m, l: m['large']['used']); check(is_big(say(p, chat=id)) and same(p), 'owned: it is put to use, and nothing is deleted for that', there(p)); do(p, delete='large'); until(p, lambda m, l: m['small']['used']); check(is_small(say(p, chat=id)) and there(p) == SMALL and ours(p) and not none(p.status()), 'owned: with that one deleted it goes on with the other', there(p))
    def returns():  # the small one is deleted while the large one is in use, comes again beside it, and they change places twice
        with lay('zurück', Two()) as p:
            go(p); id = say(p)[0]['id']; do(p, load='large'); until(p, lambda m, l: m['large']['whole'] and not l.get('job')); do(p, use='large'); until(p, lambda m, l: m['large']['used']); a = do(p, delete='small'); l = until(p, lambda m, l: not m['small']['there']); check(a[0] == 200 and there(p) == LARGE and is_big(say(p, chat=id)) and ours(p), 'owned: the small one goes while the large one is in use', [a, there(p)])
            a = do(p, load='small'); until(p, lambda m, l: m['small']['whole'] and not l.get('job')); check(a[0] == 200 and there(p) == SMALL | LARGE and entry(p, 'large')['used'] and is_big(say(p, chat=id)) and all(open(p.path('models', n), 'rb').read() == begun[n] for n in SMALL), 'owned: it comes again beside it, byte for byte', [a, there(p)])
            for to, right in (('small', is_small), ('large', is_big)): a = do(p, use=to); until(p, lambda m, l: m[to]['used']); check(a[0] == 200 and right(say(p, chat=id)) and there(p) == SMALL | LARGE and ours(p), f'owned: they change places, and both stay: {to}', [a, there(p)])
    def half():  # an unfinished one
        hub = Two(); hub.slow = 0.02
        with lay('unfertig', hub) as p:
            go(p); do(p, load='large'); p.wait(lambda s: (s.get('job') or {}).get('done', 0) > 0.2); b = say(p); do(p, stop=True); p.wait(idle); m = entry(p, 'large'); check(is_small(b) and 0 < m['part'] < len(big) and not m['whole'] and 'part' in m['can'], 'owned: a loading that was stopped is told', m)
            do(p, delete='large', part=True); l = until(p, lambda m, l: not m['large']['part']); check(there(p) == SMALL and same(p) and ours(p) and not any('piece' in n or 'part' in n for n in os.listdir(p.path('models'))), 'owned: what came of it is deleted', os.listdir(p.path('models')))
    def broken():
        with lay('kaputt', Two()) as p:
            go(p); id = say(p)[0]['id']; do(p, load='large'); until(p, lambda m, l: m['large']['whole'] and not l.get('job')); at = p.path('models', 'big.mkp'); b = open(at, 'rb').read(); open(at, 'wb').write(b[:len(b) // 2]); do(p, use='large'); l = until(p, lambda m, l: m['small']['used'] and l.get('why')); check(is_small(say(p, chat=id)) and same(p), 'owned: a broken one is not used, and that is told', l)
            do(p, load='large'); until(p, lambda m, l: m['large']['whole'] and not l.get('job') and os.path.getsize(at) == len(b)); do(p, use='large'); until(p, lambda m, l: m['large']['used']); check(is_big(say(p, chat=id)) and open(at, 'rb').read() == b, 'owned: loaded again it is whole')
            do(p, load='large'); p.wait(lambda s: s.get('job')); p.wait(idle); check(is_big(say(p, chat=id)) and open(at, 'rb').read() == b and same(p), 'owned: the one in use is loaded again', [there(p), lists(p)])
    def once_more(p):  # what the killed one had just started can hold the folder for a moment: then one opens it again
        for i in range(20):
            try: return go(p)
            except RuntimeError:
                if i == 19 or '別の窓で準備' not in p.said(): raise
                p.end(); time.sleep(0.3)
    def cut():  # it is killed in the middle of everything
        with lay('abgebrochen', Two()) as p:
            go(p); id = say(p)[0]['id']; b = p.ask('GET', '/api/chats/' + id)[1]; seen = set()
            for wish, wait in [({'load': 'small'}, t) for t in (0.02, 0.1, 0.2, 0.3, 0.5)] + [({'delete': 'small'}, t) for t in (0, 0.02, 0.05, 0.1, 0.2, 0.3)]:
                do(p, **wish); time.sleep(wait); p.p.kill(); p.gone(); once_more(p); s = p.wait(lambda s: idle(s)); time.sleep(0.2); s = p.wait(idle); bare = none(s); seen.add((*wish, bare)); good = (not {'small.mkp', 'small.gguf'} & there(p) if bare else is_small(say(p)) and {'small.mkp'} <= there(p)) and ours(p) and p.ask('GET', '/api/chats/' + id)[1] == b and (bare <= ('delete' in wish))
                if not check(good, f'owned: killed {wait} s after {wish}', [s, there(p), p.said()]): return
                if bare: do(p, load='small'); p.wait(lambda s: not none(s) and idle(s))
            check(('delete', True) in seen, 'owned: both sides of the deleting were met', seen)
        hub = Two(); hub.slow = 0.02
        with lay('abgebrochen beim Laden', hub) as p:
            go(p); do(p, load='large'); p.wait(lambda s: (s.get('job') or {}).get('done', 0) > 0.2); p.p.kill(); p.gone(); n = len(hub.asked); go(p); until(p, lambda m, l: m['large']['whole'] and not l.get('job')); more = sum(int(z) - int(a) + 1 for _, x in hub.asked[n:] if x for a, z in [x.split('=')[1].split('-')] if z); check(entry(p, 'small')['used'] and is_small(say(p)) and more < 0.95 * len(big), 'owned: killed while it loads: goes on from there by itself', [more, len(big)])
    def wrongs():
        hub = Two()
        with lay('falsch nochmal', hub) as p: go(p); hub.has['m/small.gguf'] = small[:-9] + b'something'; do(p, load='small'); l = until(p, lambda m, l: l.get('why') and not l.get('job')); check(entry(p, 'small')['used'] and same(p) and ours(p) and is_small(say(p)) and there(p) - {'again'} == SMALL and '2回とも' in l['why'], 'owned: a wrong one does not take the place of the good one', [l, os.listdir(p.path('models'))]); hub.has['m/small.gguf'] = small; do(p, load='small'); p.wait(lambda s: s.get('job')); p.wait(idle); check(same(p) and there(p) == SMALL and is_small(say(p)), 'owned: and the right one does, afterwards', [lists(p), there(p)])
    def narrow():
        with lay('kein Platz', Two(), MK_ROOM=str(len(big) // 2)) as p: go(p); m = entry(p, 'large'); a = do(p, load='large'); b = do(p, load='small'); check(m['missing'] > len(big) // 4 and a[0] == b[0] == 400 and '足りません' in json.loads(a[1])['error'] and same(p) and is_small(say(p)), 'owned: no room for both: told before', [m, a, b])
    def foreign():  # one of the person's own, from somewhere else
        with lay('fremd', Two()) as p:
            at = os.path.join(d, 'woanders'); os.makedirs(at, exist_ok=True); [shutil.copy(PACKS['talks'][:-4] + e, at) for e in ('.mkp', '.gguf')]; mine = {n: open(os.path.join(at, n), 'rb').read() for n in os.listdir(at)}; [os.remove(p.path('models', n)) for n in begun]; open(p.path('settings.txt'), 'w').write(f"model={os.path.join(at, 'talks.mkp')}\nram=1\n"); go(p); m = entry(p, 'own')
            check(m['used'] and not m['ours'] and os.path.basename(m['where']) == 'talks.mkp' and 'forget' in m['can'] and 'delete' not in m['can'], 'owned: one from elsewhere', m); do(p, delete='own'); p.wait(none); check({n: open(os.path.join(at, n), 'rb').read() for n in os.listdir(at)} == mine and ours(p), 'owned: that one stays where it is', os.listdir(at)); do(p, load='small'); p.wait(lambda s: not none(s) and idle(s)); check(is_small(say(p)), 'owned: and the standard one is loaded in its place')
        with lay('fremd, gleicher Name', Two()) as p:  # the standard one, but the person has put it there
            at = os.path.join(d, 'daneben'); os.makedirs(at, exist_ok=True); [open(os.path.join(at, n), 'wb').write(b) for n, b in begun.items()]; [os.remove(p.path('models', n)) for n in begun]; open(p.path('settings.txt'), 'w').write(f"model={os.path.join(at, 'small.mkp')}\nram=1\n"); go(p); l = [m for m in lists(p)['list'] if m['used']]; [do(p, delete=m['id']) for m in l if m['id'] != 'eyes']; p.wait(none)
            check(all(open(os.path.join(at, n), 'rb').read() == b for n, b in begun.items()) and not l[0]['ours'], 'owned: nor is the standard one deleted if it lies elsewhere', [l, os.listdir(at)])
    def his():  # a file of his own: by its name in our folder, by its place elsewhere, one that has to be converted, and what cannot be used
        with lay('eigene', Two()) as p:
            out = os.path.join(d, 'D eigene', 'モデル'); os.makedirs(out); at = os.path.join(out, 'meins.gguf'); open(at, 'wb').write(big); shutil.copy(p.path('models', 'small.mkp'), p.path('models', 'zweites.mkp')); open(p.path('models', 'kaputt.mkp'), 'wb').write(b'x' * 9999); go(p); id = say(p)[0]['id']; l = json.loads(p.ask('GET', '/api/models')[1])
            check(l['files'] == ['kaputt.mkp', 'mine.gguf', 'other.mkp', 'zweites.mkp'], 'owned: what can be chosen', l['files'])
            use = lambda path: p.ask('POST', '/api/models', {'own': path}); no = [use(x) for x in ('', out, os.path.join(out, 'nichts.gguf'), 'big.txt', 'kaputt.mkp', 'small.mkp')]; check(all(a[0] == 400 for a in no) and p.status().get('job') is None and is_small(say(p)), 'owned: what cannot be used is told at once', [a[1].decode() for a in no])
            a = use('mine.gguf'); l = until(p, lambda m, l: l.get('why') and not l.get('job')); check(a[0] == 200 and '作れませんでした' in l['why'] and open(p.path('models', 'mine.gguf'), 'rb').read() == b'mine' and is_small(say(p)), 'owned: nor one that is broken, and it stays', [a, l.get('why')])
            a = use(f' "{at}" '); p.wait(lambda s: of(s) == {} and idle(s)); e = entry(p, 'own'); check(a[0] == 200 and is_big(say(p, chat=id)) and e['used'] and not e['ours'] and e['name'] == 'meins' and open(at, 'rb').read() == big and there(p) >= SMALL, 'owned: his own, converted beside it, in the same conversation', [a, e, p.said()])
            a = p.ask('POST', '/api/models', {'use': 'small'}); p.wait(lambda s: of(s).get('now') == 0 and idle(s)); check(is_small(say(p, chat=id)) and sorted(os.listdir(out)) == ['meins.gguf', 'meins.mkp'], 'owned: and back, his files stay', [a, os.listdir(out)])
            a = use('zweites.mkp'); p.wait(lambda s: of(s) == {} and idle(s)); check(is_small(say(p, chat=id)) and entry(p, 'zweites')['used'] and entry(p, 'zweites')['ours'], 'owned: one from our folder by its name', a)
    def apart():  # the other size goes to another folder: both can be used, and each is deleted where it lies
        with lay('zwei Platten', Two()) as p:
            disk = os.path.join(d, 'D zwei', 'modelle'); go(p); a = do(p, folder=disk); m = entry(p, 'large'); check(a[0] == 200 and m['apart'] and 'load' in m['can'] and entry(p, 'small')['used'] and 'apart' not in entry(p, 'small'), 'owned: another folder for the other size', [a, m])
            do(p, load='large'); p.wait(lambda s: s.get('job')); p.wait(idle); m = entry(p, 'large'); check(m['whole'] and m['ours'] and set(os.listdir(disk)) == LARGE and there(p) == SMALL, 'owned: it goes there', [m, os.listdir(disk), there(p)]); id = say(p)[0]['id']
            do(p, use='large'); p.wait(lambda s: of(s).get('now') == 1 and idle(s)); m = entry(p, 'small'); check(is_big(say(p, chat=id)) and m['whole'] and 'use' in m['can'], 'owned: it is used from there, and the first one is still in sight', m)
            do(p, use='small'); p.wait(lambda s: of(s).get('now') == 0 and idle(s)); do(p, delete='large'); until(p, lambda m, l: not m['large']['there']); check(is_small(say(p, chat=id)) and not os.listdir(disk) and same(p) and ours(p), 'owned: and deleted there, nothing else', [os.listdir(disk), there(p)])
    def figure():  # one figure for the whole way, with the checking in it
        hub = Two(); hub.slow = 0.01; seen = []
        with lay('Anzeige', hub) as p: go(p); do(p, load='large'); p.wait(lambda s: seen.append(s.get('job')) or idle(s)); seen = [j for j in seen if j]; at = [j['done'] for j in seen]; check(at == sorted(at) and len(set(at)) > 5 and max(at) <= 1 and all(j['got'] <= len(big) for j in seen) and entry(p, 'large')['whole'], 'owned: how far it is never goes back', seen[::9])
    def alone():  # the program without the file that starts it: its folder is known by the settings, also while they name no model
        other = os.path.join(d, 'des Benutzers'); os.makedirs(other)
        with lay('allein', Two(), HOME=other, XDG_DATA_HOME=other, LOCALAPPDATA=other) as p:
            os.remove(p.path(START)); go(p); id = say(p)[0]['id']; a = p.ask('POST', '/api/models', {'delete': 'small'}); p.wait(lambda s: s.get('none')); p.end(); go(p); chats = json.loads(p.ask('GET', '/api/chats')[1]); chats = chats if isinstance(chats, list) else chats.get('chats')
            b = p.ask('POST', '/api/models', {'load': 'small'}); p.wait(lambda s: not s.get('none')); check(a[0] == b[0] == 200 and [c['id'] for c in chats] == [id] and is_small(say(p, 'three', chat=id)) and not [n for _, _, f in os.walk(other) for n in f if n == 'settings.txt'], 'owned: without a model it stays in its folder', [a, b, chats, p.said()])
    def anyone():  # any model of the hub: searched, looked at, loaded beside the others, used, gone again
        GOOD = 'Q4/gut-Q4_K_M.gguf'; sums = lambda b: hashlib.sha256(b).hexdigest(); GET = lambda path, repo='wer/gut-GGUF': {'get': {'repo': repo, 'commit': 'c0ffee', 'path': path}}
        class Pages(Two):
            def __init__(s):
                super().__init__(); s.has[GOOD] = big; s.late = GOOD; s.RequestHandlerClass = Pages.Ask; s.busy = False; s.questions = []; more = {'mine.gguf': b'x' * len(big), 'small.gguf': b'y' * len(big), 'con.gguf': b'z' * len(big), 'falsch.gguf': big[:-1] + b'?', 'mtp-gut.gguf': b'k' * 9, 'mmproj-gut.gguf': b'p' * len(big)}; s.has.update(more)
                file = lambda n, b, **x: {'rfilename': n, 'size': len(b), 'lfs': {'sha256': sums(b)}, **x}; page = lambda repo, kind='qwen4exp', files=[], **x: {'id': repo, 'sha': 'c0ffee', 'gated': False, 'downloads': 7, 'likes': 3, 'lastModified': '2026-11-30T01:02:03.000Z', 'cardData': {'license': 'mit'}, 'gguf': {'architecture': kind, 'total': len(big) * 2, 'chat_template': '{{<|im_start|>}}<script>'}, 'siblings': files, **x}
                s.pages = {p['id']: p for p in (page('wer/gut-GGUF', files=[file(GOOD, big), {'rfilename': 'ohne.gguf', 'size': len(big)}, {'rfilename': 'README.md', 'size': 5}] + [file(n, b) for n, b in more.items() if n != 'falsch.gguf'] + [file('falsch.gguf', big)]), page('wer/fremd-GGUF', 'gpt2', [file('fremd.gguf', big)]), page('wer/zu-GGUF', files=[file(GOOD, big)], gated='manual'), page('wer/leer'), page('wer/Gut-Uncensored-GGUF'), page('anders/gut-GGUF', files=[file(GOOD, big[:-1] + b'!')]))}
            class Ask(Store.Ask):
                def do_GET(s):
                    r = s.server; at = urllib.parse.urlsplit(s.path)
                    if not at.path.startswith('/api/models'): return super().do_GET()
                    r.questions.append((s.path, {k.lower(): v for k, v in s.headers.items()})); m = re.fullmatch('/api/models/(.+)/revision/main', at.path); a = list(r.pages.values()) + [{'id': '../../böse'}, {'id': 7}] if not m else r.pages.get(m[1])
                    b = json.dumps(a).encode(); s.send_response(429 if r.busy else 200 if a else 404); s.send_header('Content-Length', len(b)); s.end_headers(); s.wfile.write(b)
        hub = Pages(); find = lambda p, w, **x: p.ask('POST', '/api/models/find', {'words': w, **x}); look = lambda p, r: json.loads(p.ask('POST', '/api/models/look', {'repo': r})[1]); hubs = lambda p: [l for l in open(p.path('settings.txt'), encoding='utf-8').read().splitlines() if l.startswith('hub-')]
        with lay('irgendeins', hub) as p:
            go(p); id = say(p)[0]['id']; l = lists(p); rack = {m['id']: m for m in l['shelf']}; check(list(rack)[0] in ('small', 'large') and len(rack) > 2 and sum(m.get('best', False) for m in l['shelf']) == 1 and all(m['fits'] == 'yes' and m['note'] for m in (rack['small'], rack['large'])) and all(m['what'] and m['maker'] and (m.get('licence') or m['note']) and m['thinks'] and m['needs']['ram'] > 0 and m['needs']['disk'] >= m['size'] and m['title'] for m in rack.values()) and 'load' in rack['large']['can'] and not hub.questions, 'any: the shelf, and nothing is asked for it', rack)
            a = json.loads(find(p, ' gut & 日本 ')[1]); f = {m['repo']: m for m in a['list']}; q, head = hub.questions[-1]; check(set(f) == set(hub.pages) and f['wer/gut-GGUF']['knows'] and f['wer/gut-GGUF']['title'] == 'gut' and not f['wer/fremd-GGUF']['knows'] and 'gpt2' in f['wer/fremd-GGUF']['why'] and [r for r in f if f[r].get('note')] == ['wer/Gut-Uncensored-GGUF'] and f['wer/zu-GGUF']['locked'] and f['wer/zu-GGUF']['why'], 'any: what is found, and what of it can be used', a)
            check(urllib.parse.parse_qs(urllib.parse.urlsplit(q).query)['search'] == ['gut & 日本'] and set(head) <= {'host', 'user-agent', 'accept', 'connection', 'accept-encoding'} and head['user-agent'] == 'modelkaizo', 'any: only the words go out', [q, head])
            me = p.me; p.me = '2' * 64; no = [find(p, 'x')[0], p.ask('POST', '/api/models/look', {'repo': 'wer/gut-GGUF'})[0]]; p.me = me; n = len(hub.questions); no += [p.ask('POST', u, {'words': 'x', 'repo': 'wer/gut-GGUF'}, h)[0] for u in ('/api/models/find', '/api/models/look') for h in ({'X-Relay': '1'}, {'X-Forwarded-For': '1.2.3.4'}, {'Origin': 'http://evil.example'}, {'Sec-Fetch-Site': 'cross-site'})]; check(no == [403] * 10 and [find(p, w)[0] for w in ('', '  ', 'x' * 300)] == [400] * 3 and len(hub.questions) == n, 'any: nobody else may, and nothing is asked for nothing', no)
            hub.busy = True; a = json.loads(find(p, 'gut')[1]), look(p, 'wer/gut-GGUF'); hub.busy = False; check(all('少し待つ' in x['why'] for x in a) and look(p, 'wer/nichts')['why'] and look(p, 'http://evil.example/x/y')['why'] and look(p, 'wer/fremd-GGUF')['why'] and look(p, 'wer/leer')['why'], 'any: what goes wrong is said', a)
            no = [do(p, **GET(GOOD))[0]]; a = look(p, hub.at + '/wer/gut-GGUF'); f = {x['path']: x for x in a['files']}; check(no == [400] and set(f) == {GOOD, 'mine.gguf', 'small.gguf', 'con.gguf', 'falsch.gguf', 'ohne.gguf'} and a['best'] in (GOOD, 'falsch.gguf') and a['knows'] and a['commit'] == 'c0ffee' and f[GOOD]['fits'] == 'yes' and f[GOOD]['bits'] == 4 and not f[GOOD]['there'], 'any: what a page offers, without parts and what sees', a)
            bad_ = [n for n in f if f[n]['fits'] == 'no']; no = [do(p, **GET(n))[0] for n in bad_ + ['nichts.gguf', '../x.gguf']]; look(p, 'wer/zu-GGUF'); look(p, 'wer/fremd-GGUF'); no += [do(p, **GET(GOOD, 'wer/zu-GGUF'))[0], do(p, **GET('fremd.gguf', 'wer/fremd-GGUF'))[0]]; check(set(bad_) == {'mine.gguf', 'small.gguf', 'con.gguf', 'ohne.gguf'} and set(no) == {400} and ours(p) and same(p) and not hubs(p) and not lists(p).get('job'), 'any: a name that is taken, one that cannot be, and one without a checksum', [bad_, no])
            do(p, **GET('falsch.gguf')); l = until(p, lambda m, l: l.get('why') and not l.get('job')); e = entry(p, 'falsch'); do(p, delete='falsch', part=True); check(not e['whole'] and 'use' not in e['can'] and 'falsch' not in {m['id'] for m in lists(p)['list']} and there(p) == SMALL and same(p) and not hubs(p), 'any: a file that is not what the hub says is not used, and can be cleared away', [l, there(p), hubs(p)])
            hub.slow = 0.02; do(p, **GET(GOOD)); p.wait(lambda s: (s.get('job') or {}).get('done', 0) > 0.2); b = say(p, 'three', chat=id); p.p.kill(); p.gone(); go(p); s = p.status(); check(is_small(b) and (s.get('job') or {}).get('id') == 'gut-Q4_K_M', 'any: it is loaded while the chat goes on, and after the power failed', [s, p.said()])
            do(p, stop=True); l = until(p, lambda m, l: not l.get('job')); e = entry(p, 'gut-Q4_K_M'); hub.slow = 0; do(p, load='gut-Q4_K_M'); l = until(p, lambda m, l: m['gut-Q4_K_M']['whole'] and not l.get('job')); g = entry(p, 'gut-Q4_K_M'); check(0 < e['part'] and {'load', 'part'} <= set(e['can']) and not g['used'] and g['title'] == 'gut (Q4_K_M)' and g['maker'] == 'wer' and g['licence'] == 'mit' and is_small(say(p, chat=id)) and same(p) and ours(p), 'any: stopped, gone on with, and there beside the other', [e, g])
            do(p, use='gut-Q4_K_M'); p.wait(lambda s: of(s) == {} and idle(s)); p.end(); go(p); e = entry(p, 'gut-Q4_K_M'); check(is_big(say(p, 'four', chat=id)) and e['used'] and e['ours'] and p.status()['title'] == 'gut (Q4_K_M)' and [x['there'] for x in look(p, 'wer/gut-GGUF')['files'] if x['path'] == GOOD] == [True] and same(p), 'any: used, in the same conversation, also after the next start', [e, p.said()]); a = look(p, 'anders/gut-GGUF')['files'][0]; check(not a['there'] and a['fits'] == 'no' and do(p, **GET(GOOD, 'anders/gut-GGUF'))[0] == 400, 'any: the same name of somebody else is not taken for it', a)
            b = open(PACKS['tiny'][:-4] + '.gguf', 'rb').read(); at = os.path.join(d, 'fremder.gguf'); open(at, 'wb').write(b.replace(b'llama.attention.head_count', b'llama.attention.head_cou__')); run(whole_, 'pack', p.path('models', 'fremder.mkp'), at); shutil.copy(PACKS['words'], p.path('models', 'halber.mkp')); a = do(p, use='halber'); check(a[0] == 400 and 'words.gguf' in a[1].decode(), 'any: one without its table is not begun', a); a = do(p, use='fremder'); l = until(p, lambda m, l: l.get('why') and not l.get('job')); check(a[0] == 200 and entry(p, 'gut-Q4_K_M')['used'] and '元のモデルに戻しました' in l['why'] and is_big(say(p, chat=id)), 'any: one that does not start gives way to the one before', [a, l.get('why'), p.said()]); [do(p, delete=n) for n in ('fremder', 'halber')]
            do(p, use='small'); p.wait(lambda s: of(s).get('now') == 0 and idle(s)); do(p, delete='gut-Q4_K_M'); l = until(p, lambda m, l: 'gut-Q4_K_M' not in m); check(is_small(say(p, 'five', chat=id)) and there(p) == SMALL and ours(p) and same(p) and not hubs(p), 'any: deleted, and nothing of it is left', [there(p), hubs(p)])
            look(p, 'wer/gut-GGUF'); do(p, **GET(GOOD)); until(p, lambda m, l: m['gut-Q4_K_M']['whole'] and not l.get('job')); do(p, use='gut-Q4_K_M'); p.wait(lambda s: of(s) == {} and idle(s)); do(p, delete='gut-Q4_K_M'); p.wait(lambda s: of(s).get('now') == 0 and idle(s)); check(is_small(say(p, 'six', chat=id)) and there(p) == SMALL and not hubs(p), 'any: deleted while it is in use, the standard one takes its place', [there(p), hubs(p), p.said()])
        with lay('anderswo', hub, HOME=os.path.join(d, 'sonst')) as p:  # the standard one lies on another drive: the others go there, too, and stay ours
            at = os.path.join(d, 'E'); os.makedirs(at); [shutil.move(p.path('models', n), at) for n in begun]; open(p.path('settings.txt'), 'w').write(f"model={os.path.join(at, 'small.mkp')}\nram=1\n"); go(p); id = say(p)[0]['id']; look(p, 'wer/gut-GGUF'); do(p, **GET(GOOD)); until(p, lambda m, l: m['gut-Q4_K_M']['whole'] and not l.get('job')); do(p, use='gut-Q4_K_M'); p.wait(lambda s: of(s) == {} and idle(s)); e = entry(p, 'gut-Q4_K_M'); m = entry(p, 'small')
            check(is_big(say(p, 'two', chat=id)) and e['used'] and e['ours'] and os.path.exists(os.path.join(at, 'gut-Q4_K_M.mkp')) and 'use' in m['can'], 'any: beside the standard one on another drive', [e, m]); do(p, delete='gut-Q4_K_M'); p.wait(lambda s: of(s).get('now') == 0 and idle(s)); check(is_small(say(p, 'three', chat=id)) and set(os.listdir(at)) == SMALL, 'any: and gone from there', os.listdir(at))
    for f in (used, both, returns, half, broken, cut, wrongs, narrow, foreign, apart, figure, his, alone, anyone) if owned else (whole, room, away, by_itself, wrong, dies, outside, falls):
        try: f()
        except Exception as e: check(False, f'sizes: {f.__name__} broke off', f'{type(e).__name__} {str(e)[:3000]}')

def owned(d): sizes(d, True)

def power(d):  # it fails after every step, once with a new version that is good and then with one that is not
    STEPS = [('loaded', 1), ('half', 1), ('written', 1), ('complete', 1), ('tried', 1), ('ended', 1), ('away', 1), ('placed', 1), ('started', 1), ('answered', 1), ('silent', 0), ('back', 0)]
    def one(cut, good, after):  # after: whether the next start is by the file that people open
        what = f'power fails at "{cut}"' + ('' if good else ', the new version does not answer'); r, p = new(os.path.join(d, cut + str(good)), does='' if good else 'ends', cut=cut)
        with p.start():
            id = p.talk(text='one two')[0]['id']; open(p.path('mine.txt'), 'w').write('x'); p.mine.add('mine.txt'); os.makedirs(p.path('updates'), exist_ok=True); open(p.path('updates', 'mine.txt'), 'w').write('x'); before = p.ask('GET', '/api/chats/' + id)[1]; p.install(); p.gone(); left = p.files()
            if os.path.exists(p.path(NAME)) and p.is_(os.path.join('..', NAME)) == '1.0.0': p.put('1.0.0')  # the same without the fault
            for n in p.files()[1]:
                if n == 'old-' + NAME: write(p.path('updates', n), program('1.0.0', **{'from': r.at}))
            p.start(by=after and START); s = p.wait(lambda s: s['version'] == '1.0.0' or good); p.settled()
            same = p.ask('GET', '/api/chats/' + id)[1] == before; top, inside = p.files(); inside.pop('mine.txt'); kept = {k: v for k, v in inside.items() if k not in ('settings', 'running', 'ready')}
            if windows and kept.pop('gone-' + NAME, ''): p.end(); p.start(); time.sleep(0.3); check('gone-' + NAME not in p.files()[1], what + ': what still ran goes at the next start', p.files())  # the keeper was the one that did not answer
            check(same and p.is_(os.path.join('..', NAME)) == s['version'] and set(top) <= p.mine | {'updates'} and kept in ({}, {f'previous-{NAME}': '1.0.0'}), f'{what}: {s["version"]} starts, nothing is lost and nothing left', [same, s, left, p.files()])
            check(os.path.exists(p.path('mine.txt')) and os.path.exists(p.path('updates', 'mine.txt')), 'other files are not touched'); p.install() if s['version'] == '1.0.0' and good else None; p.wait(lambda s: s['version'] == '1.1.0') if good else None
    r, p = new(os.path.join(d, 'loading')); r.slow = 0.3
    with p.start():
        p.install(); p.wait(lambda s: s['update'].get('done', 0) > 0.1); p.end(); left = p.files(); r.slow = 0; p.start(); s = p.offered(); check(p.clean() and s['version'] == '1.0.0', 'ended while it is loading: nothing is left', [left, p.files()]); p.install(); p.wait(lambda s: s['version'] == '1.1.0')
    for _ in at_once([lambda c=c, g=g: one(c, g, True) for c, both in STEPS for g in ((1, 0) if both and c in ('placed', 'started') else (both,))]): pass

os.environ.update(NO_PROXY='127.0.0.1', no_proxy='127.0.0.1'); os.environ.pop('DISPLAY', None); os.environ.pop('WAYLAND_DISPLAY', None)
with tempfile.TemporaryDirectory(dir=os.path.dirname(os.path.abspath(sys.argv[1])) if windows else None, ignore_cleanup_errors=True) as d:  # there, as the other disk of GitHub's Windows takes seconds for each write that has to be safe
    whole = whole_ = os.path.join(d, NAME); open(whole, 'wb').write(trial); os.chmod(whole, 0o755); PACKS = {'tiny': make(whole, d, 'tiny', 'llama'), 'talks': make(whole, d, 'talks', 'qwen4exp', json.dumps({'<think>': 'tick ', 'tick ': 'tick '})), 'words': make(whole, d, 'words', 'qwen4exp', json.dumps({'\n': 'w0 ', **{f'w{i} ': f'w{(i + 1) % 40} ' for i in range(40)}})), 'many': make(whole, d, 'many', 'qwen4exp', 'many')}
    def case(f):
        os.makedirs(os.path.join(d, f.__name__))
        try: f(os.path.join(d, f.__name__))
        except Exception as e: check(False, f.__name__ + ' broke off', f'{type(e).__name__} {e}')
    cases = [listed, found, changed, automatic, refused, back, writing, limited, seeing, carded, failing, sizes, owned, power]
    for _ in at_once([lambda f=f: case(f) for f in cases if len(sys.argv) < 3 or f.__name__ in sys.argv[2:]]): pass
slowest = sorted((p.slowest for p in Place.all), reverse=True)[:5]; check(slowest[0][0] < 10, 'no request waits long', slowest); sys.exit(check.bad != 0)
