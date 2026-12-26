# Updates: update.py TRIAL [CASE...], with the program that `modelkaizo_trial` makes: it says it is whatever version stands in its file, and
# takes others from the small server here, which plays the place where releases lie. The power fails after every single step once.
import hashlib, http.client, http.server, io, json, os, re, shutil, subprocess, sys, tarfile, tempfile, threading, time, zipfile
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')); from tools import *; sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..', 'tools')); import release_notes
trial = open(os.path.abspath(sys.argv[1]), 'rb').read(); windows = os.name == 'nt'; NAME = 'modelkaizo' + '.exe' * windows; ARCHIVE = 'modelkaizo-windows.zip' if windows else 'modelkaizo-linux.tar.gz'
root = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..'); START = 'start.bat' if windows else 'start.sh'; check = Checks(); sys.stdout.reconfigure(encoding='utf-8')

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
        s.d = os.path.join(d, 'わたしの モデル'); s.releases = releases; s.port = free_port(); s.me = '1' * 64; s.p = None; Place.all.append(s); os.makedirs(s.d, exist_ok=True)
        s.put(version, **more); shutil.copy(os.path.join(root, START), s.d); shutil.copy(PACKS[pack], s.path('m.mkp')); shutil.copy(PACKS['talks'][:-4] + '.gguf', s.d) if pack == 'talks' else None
        open(s.path('settings.txt'), 'w').write('model=m.mkp\nthreads=1\n'); s.mine = {'settings.txt', 'm.mkp', START, NAME, 'chats', 'talks.gguf'} | ({'running'} if windows else set())  # that hidden one marks the folder of conversations as taken
    def path(s, *n): return os.path.join(s.d, *n)
    def put(s, version, **more): open(s.path(NAME), 'wb').write(program(version, **{'from': s.releases.at, **more})); os.chmod(s.path(NAME), 0o755)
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
        s.p = subprocess.Popen((['cmd', '/c'] if by and windows else []) + how + ([] if by else ['start']) + ['--port', str(s.port), '--ram', '1', '--ctx', '1024', '--search', 'off', *more], cwd=s.d, stdin=subprocess.DEVNULL, stdout=s.log, stderr=s.log, start_new_session=not windows, env={**os.environ, **at_home(os.path.join(os.path.dirname(s.d), 'profile'))})
    def ask(s, method, path, body=None, head={}):
        c = http.client.HTTPConnection('127.0.0.1', s.port, timeout=60); t = time.time(); at = 'no connection'
        try: c.connect(); at = 'no answer'; c.request(method, path, None if body is None else json.dumps(body), {'X-Secret': s.me, 'Content-Type': 'application/json', **head}); r = c.getresponse(); at = 'no end'; return r.status, r.read()
        except TimeoutError: raise RuntimeError(f'{method} {path}: {at} within a minute. {s.said()} {s.files()}')
        finally: c.close(); s.slowest = max(s.slowest, (round(time.time() - t, 1), f'{method} {re.sub("[0-9]+-[0-9]+", "ID", path)}, {at}'))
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
        if s.p and s.p.poll() is None: subprocess.run(['taskkill', '/T', '/F', '/PID', str(s.p.pid)], capture_output=True) if windows else os.killpg(s.p.pid, 9)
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
        said = []; t = threading.Thread(target=lambda: said.extend(p.talk(text='one', options={'max_tokens': 1e6, 'temperature': 0, 'effort': 'high'}))); p.offered(); t.start(); id = p.wait(lambda s: s['answering'])['answering']; p.install(); s = p.wait(lambda s: s['update']['step'] == 'waiting')
        check(s['answering'] == id and s['version'] == '1.0.0', 'waits for the answer', s); time.sleep(0.5); check(p.status()['version'] == '1.0.0', 'as long as it takes'); check(p.ask('POST', '/api/stop', {'chat': id})[0] == 200, 'which can be stopped')
        t.join(); s = p.wait(lambda s: s['version'] == '1.1.0'); m = json.loads(p.ask('GET', '/api/chats/' + id)[1])['messages']; check(said[-1]['type'] == 'done' and m[-1]['text'] + m[-1].get('think', '') == ''.join(x.get('delta', '') for x in said) and len(m) == 2, 'then it changes, and the answer is whole', [said[-1], m[-1]])

def power(d):  # it fails after every step, once with a new version that is good and then with one that is not
    STEPS = [('loaded', 1), ('half', 1), ('written', 1), ('complete', 1), ('tried', 1), ('ended', 1), ('away', 1), ('placed', 1), ('started', 1), ('answered', 1), ('silent', 0), ('back', 0)]
    def one(cut, good, after):  # after: whether the next start is by the file that people open
        what = f'power fails at "{cut}"' + ('' if good else ', the new version does not answer'); r, p = new(os.path.join(d, cut + str(good)), does='' if good else 'ends', cut=cut)
        with p.start():
            id = p.talk(text='one two')[0]['id']; open(p.path('mine.txt'), 'w').write('x'); p.mine.add('mine.txt'); os.makedirs(p.path('updates'), exist_ok=True); open(p.path('updates', 'mine.txt'), 'w').write('x'); before = p.ask('GET', '/api/chats/' + id)[1]; p.install(); p.gone(); left = p.files()
            if os.path.exists(p.path(NAME)) and p.is_(os.path.join('..', NAME)) == '1.0.0': p.put('1.0.0')  # the same without the fault
            for n in p.files()[1]:
                if n == 'old-' + NAME: open(p.path('updates', n), 'wb').write(program('1.0.0', **{'from': r.at}))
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
    whole = os.path.join(d, NAME); open(whole, 'wb').write(trial); os.chmod(whole, 0o755); PACKS = {'tiny': make(whole, d, 'tiny', 'llama'), 'talks': make(whole, d, 'talks', 'qwen4exp', json.dumps({'<think>': 'tick ', 'tick ': 'tick '}))}
    def case(f):
        os.makedirs(os.path.join(d, f.__name__))
        try: f(os.path.join(d, f.__name__))
        except Exception as e: check(False, f.__name__ + ' broke off', f'{type(e).__name__} {e}')
    cases = [listed, found, changed, automatic, refused, back, writing, power]
    for _ in at_once([lambda f=f: case(f) for f in cases if len(sys.argv) < 3 or f.__name__ in sys.argv[2:]]): pass
slowest = sorted((p.slowest for p in Place.all), reverse=True)[:5]; check(slowest[0][0] < 10, 'no request waits long', slowest); sys.exit(check.bad != 0)
