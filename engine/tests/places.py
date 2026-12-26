# That everything lies in one folder and nothing outside of it, from the first start on, whenever that is stopped: places.py PROGRAM [SEED]
# And that what earlier versions kept elsewhere is found again.
import hashlib, http.server, random, shutil, sys, urllib.parse
from tools import *
program = os.path.abspath(sys.argv[1]); seed = int(sys.argv[2]) if len(sys.argv) > 2 else time.time_ns() % 100000; check = Checks(); windows = os.name == 'nt'; NAME = 'modelkaizo' + '.exe' * windows; store = {}
KEYS = r'(\.config/)?modelkaizo/(secret|part-[0-9a-f]{16})'; OURS = [NAME, 'start.sh', 'settings.txt', 'models/tiny.mkp', *('chats/' + x for x in CHATS)]; LOADING = ['downloads.json', r'(downloads\.json|settings\.txt)\.tmp', r'models/tiny\.(gguf|gguf\.part|mkp\.part|mkp\.part\.plan(\.new)?|mkp\.piece-\d+-\d*)', r'chats/(\.need\.(kv|rec)|.*\.tmp)']

class Hub(http.server.BaseHTTPRequestHandler):  # it has one model and takes its time. Files in /whole are only sent as a whole
    def log_message(s, *_): pass
    def do_GET(s):
        path = urllib.parse.unquote(s.path.split('?')[0]); body = store['tiny.gguf']; r = re.fullmatch(r'bytes=(\d+)-(\d*)', s.headers.get('Range') or '') if 'resolve' in path else None; first = int(r[1]) if r else 0; r = r if first or '/whole/' not in path else None; end = min(len(body), int(r[2] or len(body)) + 1) if r else len(body)
        if 'resolve' not in path: body = json.dumps({'sha': 'c0ffee', 'gated': False, 'cardData': {'license': 'mit'}, 'gguf': {'architecture': 'llama'}, 'siblings': [{'rfilename': 'tiny.gguf', 'size': len(body), 'lfs': {'sha256': hashlib.sha256(body).hexdigest()}}]}).encode()
        s.send_response(206 if r else 200); s.send_header('Content-Length', (end if 'resolve' in path else len(body)) - first); r and s.send_header('Content-Range', f'bytes {first}-{end - 1}/{len(body)}'); s.end_headers()
        try:
            for i in range(first, end if 'resolve' in path else len(body), len(body) // 20 + 1): s.wfile.write(body[i:min(end, len(body), i + len(body) // 20 + 1) if 'resolve' in path else len(body)]); time.sleep(0.08 * ('resolve' in path))
        except OSError: pass

class Outside:  # where a program could leave something: fresh folders for a home, for temporary files and to start in
    def __init__(s, at): s.at = at; [os.makedirs(os.path.join(at, x)) for x in ('home', 'temp', 'here')]; s.home, s.temp, s.here = (os.path.join(at, x) for x in ('home', 'temp', 'here'))
    def env(s, **more): return {**{k: v for k, v in os.environ.items() if not k.startswith('XDG_') and k not in ('DISPLAY', 'WAYLAND_DISPLAY')}, 'HOME': s.home, **{k: s.temp for k in ('TMPDIR', 'TMP', 'TEMP')}, **({'LOCALAPPDATA': s.home, 'APPDATA': s.home, 'USERPROFILE': s.home} if windows else {}), 'HF_ENDPOINT': hub, 'NO_PROXY': '127.0.0.1', 'no_proxy': '127.0.0.1', **more}
    def left(s): return odd(tree(s.home), [KEYS]) + tree(s.temp) + tree(s.here) + folders(s.temp) + folders(s.here) + [x for x in folders(s.home) if not re.fullmatch(r'\.config|(\.config/)?modelkaizo', x)]
    def data(s): return os.path.join(s.home, 'modelkaizo') if windows else os.path.join(s.home, '.local', 'share', 'modelkaizo')

class Started(Server):  # by a double click, by somebody who answers what he is asked
    def __init__(s, out, folder, answers, chats=None, me=None, how=('start',), env={}, wait=True):
        s.port = free_port(); s.said = tempfile.TemporaryFile('w+', encoding='utf-8', errors='replace'); s.how = [os.path.join(folder, NAME), *how, '--port', str(s.port), '--ram', '1', '--ctx', '4096', '--threads', '1', '--search', 'https://127.0.0.1:1/', '--update', 'off']
        s.env = out.env(**env); s.cwd = out.here; s.answers = answers; s.me = me or secrets.token_hex(32); s.chats = chats or os.path.join(folder, 'chats'); s.start() if wait else s.launch()
    def launch(s):
        s.p = subprocess.Popen(s.how, stdin=subprocess.PIPE, stdout=s.said, stderr=s.said, env=s.env, cwd=s.cwd)
        try: s.p.stdin.write(('\n'.join(s.answers) + '\n').encode()); s.p.stdin.close()
        except OSError: pass  # it has ended already
    def start(s):
        s.launch()
        for _ in range(3000):
            try: s.get('/api/status'); return
            except OSError: time.sleep(0.02)
            if s.p.poll() is not None: break
        s.end(); raise RuntimeError('the server does not answer: ' + s.words())
    def __exit__(s, *_): s.end(); s.said.close()

def unpacked(at, start=True):  # the program, in a folder of its own
    os.makedirs(at); shutil.copy(program, os.path.join(at, NAME)); start and put(os.path.join(at, 'start.sh')); return at

def one_folder(d, repo='some'):  # from nothing to a chat, stopped again and again on the way, and then everything one can do
    rng = random.Random(seed); out = Outside(os.path.join(d, 'out')); at = unpacked(os.path.join(d, 'my 日本 folder')); wrong = []; n = 0; models = os.path.join(at, 'models')
    while not os.path.exists(os.path.join(at, 'settings.txt')) and n < 60:  # which is written when the model has proved to work
        n += 1; s = Started(out, at, ['2', f'{hub}/{repo}/tiny', '', 'y'] if not os.path.exists(os.path.join(at, 'models', 'tiny.mkp')) else ['1'], wait=False); time.sleep(rng.uniform(0.05, 0.6 + n * 0.1)); s.end(); s.said.close(); size = lambda: sum(os.path.getsize(os.path.join(models, x)) for x in os.listdir(models)) if os.path.exists(models) else 0; x = size(); time.sleep(0.2); shown = windows and os.path.exists(os.path.join(at, 'settings.txt')); wrong += odd(tree(at), OURS + LOADING) + [f for f in out.left() if not shown or 'modelkaizo' in f] + ['it goes on'] * (size() != x)  # shown: only the last of these starts comes so far that the browser opens, and what that one writes has other names
    check(not wrong and n > 2, f'a first start that is stopped {n} times leaves only what the next one goes on with ({repo}, seed {seed})', wrong)
    if repo == 'whole': return
    old, late = ([f'{x}.{e}' for e in ('gguf', 'gguf.part', 'mkp.part', 'mkp.part.plan', 'mkp.piece-7-0')] for x in ('old', 'late')); [put(os.path.join(models, x), hours=400 * (x in old)) for x in old + late]  # downloads nobody went on with
    lost = json.dumps([{'folder': models, 'model': x + '.mkp', 'files': [x + '.gguf', '../../letter.txt']} for x in ('old', 'late')]); put(os.path.join(at, 'downloads.json'), lost.encode()); put(os.path.join(models, 'mine.gguf.part'), hours=9999)
    if not windows:
        with Started(out, at, []) as s:
            s.me = json.loads(s.ask('POST', '/api/enter', {'code': re.findall(r'#code=(\w+)', s.words())[-1]})[1])['secret']; quiet(s); now = lambda: {x for x in os.listdir(models) if x != 'tiny.mkp'}
            for _ in range(200):
                if not now() & set(old): break
                time.sleep(0.05)
            check(now() == {*late, 'mine.gguf.part'}, 'a download that was given up goes after two weeks', now()); p = s.get('/api/place'); s.ask('POST', '/api/place', {}); check(p['again'] > 0 and now() == {'mine.gguf.part'} and not os.path.exists(os.path.join(at, 'downloads.json')), 'with the button at once, but nothing that is not ours', [p, now()])
    [os.remove(os.path.join(a, x)) for a in (models, at) for x in os.listdir(a) if re.match(r'(old|late|mine)\.|downloads', x)]
    if windows: out = Outside(os.path.join(d, 'out2'))  # from here on without the start that opens a browser: that one writes a lot into its home
    how = ('serve', os.path.join(at, 'models', 'tiny.mkp')) if windows else ('start',)
    with Started(out, at, [], how=how) as s:
        quiet(s); check('ダウンロード' not in s.words(), 'then it does not ask any more', s.words()); left = odd(tree(at), OURS); check(not left and not out.left(), 'nothing is left of that, and there is nothing elsewhere', left + out.left())
        for i in range(3):
            s.ask('POST', '/api/rules', {'text': f'Regel {i}'}); a = send(s, text='hallo ' * 40, files=[text(s, 'eins zwei drei')], search=True); send(s, a.id, 'weiter'); b = send(s, text='noch eine'); s.ask('POST', f'/api/chats/{b.id}', {'title': 'x'}); s.ask('DELETE', '/api/chats/' + a.id); quiet(s)
            f = text(s, 'wartet'); s.ask('POST', '/api/early', {'chat': '1-1', 'files': [f], 'text': 'a', 'options': {}}); time.sleep(rng.uniform(0, 0.1)); s.end(); s.start(); s.ask('DELETE', '/api/files/' + f); quiet(s)
        left = odd(tree(at), OURS); check(not left and not out.left() and len(s.get('/api/chats')) == 3, 'and after all one can do with a chat, with stops in between', left + out.left()); s.ask('POST', '/api/rules', {'text': ''})
        for c in s.get('/api/chats'): s.ask('DELETE', '/api/chats/' + c['id'])
        quiet(s); s.end(); left = [x for x in tree(at) if not re.fullmatch(rf'{NAME}|start\.sh|settings\.txt|models/tiny\.mkp|chats/(\.need\.json|\.start-.*)', x)]; check(not left, 'of deleted conversations nothing is left', left)

def writable(d):  # not where the program lies
    a = unpacked(os.path.join(d, 'fixed')); out = Outside(os.path.join(d, 'user')); os.chmod(a, 0o555)
    try:
        with Started(out, a, ['2', store['pack']], os.path.join(out.data(), 'chats')) as s: send(s, text='x'); quiet(s); check('書き込めない' in s.words() and sorted(os.listdir(a)) == sorted([NAME, 'start.sh']), 'where nothing can be written it goes to the folder of the user', s.words())
    finally: os.chmod(a, 0o755)

def elsewhere(d):  # which folder it is
    pack = os.path.join(d, 'one', 'models', 'tiny.mkp'); os.makedirs(os.path.dirname(pack)); shutil.copyfile(store['pack'], pack); me = secrets.token_hex(32); n = [0]
    def case(what, folder, chats, answers=(), out=None, titles=None, said=(), **more):  # one start; where its conversations are, and which
        out = out or Outside(os.path.join(d, f'o{n[0]}')); n[0] += 1
        with Started(out, folder, list(answers), chats, me, **more) as s:
            quiet(s); t = [c['title'] for c in s.get('/api/chats')]; a = send(s, text='neu'); quiet(s); w = s.words(); ok = os.path.exists(os.path.join(home(chats), a.id)) and (titles is None or t == titles) and all(x in w for x in said); check(ok, what, [t, w]); return out
    def talks(folder):  # with a conversation in it
        with Server(program, pack, folder) as s: s.me = me; s.say(text='alt', max_tokens=4); quiet(s)
    def old(folder, model, chats): talks(chats); put(os.path.join(folder, 'settings.txt'), f'# modelkaizo\r\nram=1\r\nmodel={model}\r\n'); return os.path.join(folder, 'settings.txt')
    a = unpacked(os.path.join(d, 'downloads'), start=False); put(os.path.join(a, 'letter.txt')); out = Outside(os.path.join(d, 'alone')); case('a program among other files keeps its data in the folder of the user', a, os.path.join(out.data(), 'chats'), ['2', pack], out, [], ['専用のフォルダ', out.data()]); check(sorted(os.listdir(a)) == sorted([NAME, 'letter.txt']), 'and leaves the others alone', os.listdir(a))
    shutil.copy(program, os.path.join(unpacked(os.path.join(d, 'again')), NAME)); os.remove(os.path.join(d, 'again', 'start.sh')); case('from wherever it is started', os.path.join(d, 'again'), os.path.join(out.data(), 'chats'), [], out, ['neu'])
    # As versions before this one left it.
    a = unpacked(os.path.join(d, 'cloud', 'mk')); out = Outside(os.path.join(d, 'onedrive')); m = os.path.join(out.data(), 'models'); shutil.copytree(os.path.dirname(pack), m); old(a, os.path.join(m, 'tiny.mkp'), os.path.join(m, 'chats')); os.makedirs(os.path.join(a, 'models'))
    case('OneDrive does not get to see any of it, and the old conversations are there', a, os.path.join(m, 'chats'), [], out, ['alt'], ['OneDrive'], env={'OneDrive': os.path.join(d, 'cloud')}); check(sorted(os.listdir(a)) == sorted([NAME, 'start.sh']) and 'ram=1' in open(os.path.join(out.data(), 'settings.txt')).read(), 'the settings have moved out of there', os.listdir(a))
    a = unpacked(os.path.join(d, 'old')); shutil.copytree(os.path.dirname(pack), os.path.join(a, 'models')); f = old(a, 'models/tiny.mkp', os.path.join(a, 'models', 'chats')); was = open(f, 'rb').read(); case('what lay beside the program stays there', a, os.path.join(a, 'models', 'chats'), [], None, ['alt']); check(open(f, 'rb').read() == was and not os.path.exists(os.path.join(a, 'chats')), 'as it was')
    out = Outside(os.path.join(d, 'cwd')); shutil.copytree(os.path.dirname(pack), os.path.join(out.here, 'models')); old(out.here, 'models/tiny.mkp', os.path.join(out.here, 'models', 'chats')); b = unpacked(os.path.join(d, 'other')); case('so does what lay in the folder it was started in', b, os.path.join(out.here, 'models', 'chats'), [], out, ['alt']); check(sorted(os.listdir(b)) == sorted([NAME, 'start.sh']), 'with nothing beside the program', os.listdir(b))
    a = unpacked(os.path.join(d, 'held')); f = os.path.join(a, 'settings.txt'); put(f, f'dir={d}/gone\nmodel={pack}\n'); os.chmod(f, 0)
    if not os.access(f, os.R_OK): p = Started(Outside(os.path.join(d, 'holder')), a, ['1'], wait=False); p.p.wait(60); os.chmod(f, 0o600); check('ファイルを読めません' in p.words() and open(f).read() == f'dir={d}/gone\nmodel={pack}\n' and not os.path.exists(os.path.join(a, 'chats')), 'settings that cannot be read are not begun anew', p.words()); p.said.close()  # not as root, nor on Windows
    far = os.path.join(d, 'far'); shutil.copytree(os.path.dirname(pack), far); a = unpacked(os.path.join(d, 'near')); old(a, os.path.join(far, 'tiny.mkp'), os.path.join(far, 'chats')); case('and what lies beside a model elsewhere', a, os.path.join(far, 'chats'), [], None, ['alt'], [os.path.join(far, 'chats')])
    s = os.path.join(a, 'settings.txt'); x = open(s, encoding='utf-8').read(); open(s, 'w', encoding='utf-8').write(''.join(l + '\n' for l in x.splitlines() if not l.startswith('model='))+ f'model={pack}\n'); case('also with another model', a, os.path.join(far, 'chats'), [], None, ['neu', 'alt'])
    os.rename(far, far + '2'); p = Started(Outside(os.path.join(d, 'gone')), a, [], wait=False); p.p.wait(60); check('会話のフォルダが見つかりません' in p.words() and not os.path.exists(far), 'if that is missing it does not begin a new one', p.words()); p.said.close()

with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as d:
    store['pack'] = make(program, d, 'tiny', 'llama'); store['tiny.gguf'] = open(os.path.join(d, 'tiny.gguf'), 'rb').read(); web = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Hub); threading.Thread(target=web.serve_forever, daemon=True).start(); hub = f'http://127.0.0.1:{web.server_port}'
    check.attempt('one folder', lambda: one_folder(os.path.join(d, 'a'))); check.attempt('whole files', lambda: one_folder(os.path.join(d, 'e'), 'whole')); (windows or os.geteuid() == 0) or check.attempt('writable', lambda: writable(os.path.join(d, 'c'))); check.attempt('elsewhere', lambda: elsewhere(os.path.join(d, 'b')))
sys.exit(check.bad != 0)
