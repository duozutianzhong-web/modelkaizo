# That everything lies in one folder and nothing outside of it, from the first start on, whenever that is stopped: places.py PROGRAM [SEED]
# And that what earlier versions kept elsewhere is found again.
import hashlib, http.server, random, shutil, sys, urllib.parse
from tools import *
program = os.path.abspath(sys.argv[1]); seed = int(sys.argv[2]) if len(sys.argv) > 2 else time.time_ns() % 100000; check = Checks(); windows = os.name == 'nt'; NAME = 'modelkaizo' + '.exe' * windows; store = {}
KEYS = r'(\.config/)?modelkaizo/(secret|part-[0-9a-f]{16}|folders\.json(\.tmp)?)'; OURS = [NAME, 'start.sh', 'settings.txt', 'models/tiny.mkp', *('chats/' + x for x in CHATS)]; LOADING = ['downloads.json', r'(downloads\.json|settings\.txt)\.tmp', r'models/(again/)?tiny\.(gguf|gguf\.part|mkp\.part|mkp\.part\.plan(\.new)?|mkp\.piece-\d+-\d*)', 'models/again/tiny.mkp', r'chats/(\.need\.(kv|rec)|.*\.tmp)']

class Hub(http.server.BaseHTTPRequestHandler):  # it has one model and takes its time. Files in /whole are only sent as a whole
    def log_message(s, *_): pass
    def do_GET(s):
        path = urllib.parse.unquote(s.path.split('?')[0]); body = store['tiny.gguf']; r = re.fullmatch(r'bytes=(\d+)-(\d*)', s.headers.get('Range') or '') if 'resolve' in path else None; first = int(r[1]) if r else 0; r = r if first or '/whole/' not in path else None; end = min(len(body), int(r[2] or len(body)) + 1) if r else len(body)
        if 'resolve' not in path: body = json.dumps({'sha': 'c0ffee', 'gated': False, 'cardData': {'license': 'mit'}, 'gguf': {'architecture': 'llama'}, 'siblings': [{'rfilename': 'tiny.gguf', 'size': len(body), 'lfs': {'sha256': hashlib.sha256(body).hexdigest()}}]}).encode()
        s.send_response(206 if r else 200); s.send_header('Content-Length', (end if 'resolve' in path else len(body)) - first); r and s.send_header('Content-Range', f'bytes {first}-{end - 1}/{len(body)}'); s.end_headers()
        try:
            for i in range(first, end if 'resolve' in path else len(body), len(body) // 20 + 1): s.wfile.write(body[i:min(end, len(body), i + len(body) // 20 + 1) if 'resolve' in path else len(body)]); time.sleep(0.08 * ('resolve' in path))
        except OSError: pass

BROWSER = re.compile(r'(AppData(/Local(Low)?)?(/|$))?(Microsoft(/.*)?)?') if windows else re.compile('')  # what Edge, which the program opens, may leave in a profile when it comes so far
class Outside:  # where a program could leave something: fresh folders for a home, for temporary files and to start in
    def __init__(s, at): s.at = at; [os.makedirs(os.path.join(at, x)) for x in ('home', 'temp', 'here')]; s.home, s.temp, s.here = (os.path.join(at, x) for x in ('home', 'temp', 'here'))
    def env(s, **more): return {**{k: v for k, v in os.environ.items() if not k.startswith('XDG_') and k not in ('DISPLAY', 'WAYLAND_DISPLAY')}, 'HOME': s.home, **{k: s.temp for k in ('TMPDIR', 'TMP', 'TEMP')}, **({'LOCALAPPDATA': s.home, 'APPDATA': s.home, 'USERPROFILE': s.home} if windows else {}), 'HF_ENDPOINT': hub, 'NO_PROXY': '127.0.0.1', 'no_proxy': '127.0.0.1', **more}
    def left(s): return [x for x in odd(tree(s.home), [KEYS]) + tree(s.temp) + tree(s.here) + folders(s.temp) + folders(s.here) + [x for x in folders(s.home) if not re.fullmatch(r'\.config|(\.config/)?modelkaizo', x)] if not BROWSER.fullmatch(x)]
    def data(s): return os.path.join(s.home, 'modelkaizo') if windows else os.path.join(s.home, '.local', 'share', 'modelkaizo')

class Started(Server):  # by a double click, with nobody at the keyboard. The page can take a model: own()
    def __init__(s, out, folder, chats=None, me=None, how=('start',), env={}, wait=True):
        s.port = free_port(); s.said = tempfile.TemporaryFile('w+', encoding='utf-8', errors='replace'); s.how = [os.path.join(folder, NAME), *how, '--port', str(s.port), '--ram', '1', '--ctx', '4096', '--threads', '1', '--search', 'https://127.0.0.1:1/', '--update', 'off']
        s.env = out.env(**env); s.cwd = out.here; s.me = me or secrets.token_hex(32); s.chats = chats or os.path.join(folder, 'chats'); s.start() if wait else s.launch()
    def launch(s):
        s.p = subprocess.Popen(s.how, stdin=subprocess.DEVNULL, stdout=s.said, stderr=s.said, env=s.env, cwd=s.cwd)
    def start(s):
        s.launch()
        for _ in range(3000):
            try: s.get('/api/status'); return
            except OSError: time.sleep(0.02)
            if s.p.poll() is not None: break
        s.end(); raise RuntimeError('the server does not answer: ' + s.words())
    def __exit__(s, *_): s.end(); s.said.close()
    def owner(s): me = s.me; s.me = json.loads(s.ask('POST', '/api/enter', {'code': re.findall(r'#code=(\w+)', s.words())[-1]})[1])['secret']; return me
    def own(s, pack):  # chosen in the page, and opened from the next start on, as nobody is there who starts it again
        me = s.owner(); a = s.ask('POST', '/api/models', {'own': pack}); s.me = me; s.end(); s.start(); assert a[0] == 200 and not s.get('/api/status').get('none'), [a, s.words()]; return s

def unpacked(at, start=True):  # the program, in a folder of its own
    os.makedirs(at); shutil.copy(program, os.path.join(at, NAME)); start and put(os.path.join(at, 'start.sh')); return at

def one_folder(d, repo='some'):  # from nothing to a chat, stopped again and again on the way, and then everything one can do
    rng = random.Random(seed); out = Outside(os.path.join(d, 'out')); at = unpacked(os.path.join(d, 'my 日本 folder')); wrong = []; n = 0; models = os.path.join(at, 'models')
    kept = lambda: open(f).read() if os.path.exists(f := os.path.join(at, 'settings.txt')) else ''
    while ('\nmodel=' not in '\n' + kept() or 'model-trying' in kept()) and n < 60:  # until the model has proved to work. again/: stopped twice while it was opened, it is given up, and the page takes it anew
        n += 1; s = Started(out, at, wait=False); time.sleep(rng.uniform(0.05, 0.6 + n * 0.1))
        if 'model-none' in kept() and 'model-fetch' not in kept():  # the page takes it, once; then the download goes on by itself
            try: s.owner(); r = json.loads(s.ask('POST', '/api/models/look', {'repo': f'{hub}/{repo}/tiny'})[1]); s.ask('POST', '/api/models', {'get': {'repo': r['repo'], 'commit': r['commit'], 'path': r['files'][0]['path']}}); time.sleep(rng.uniform(0, 0.4))
            except (OSError, IndexError, KeyError, ValueError): pass  # stopped before that
        s.end(); s.said.close(); size = lambda: sum(os.path.getsize(os.path.join(models, x)) for x in os.listdir(models)) if os.path.exists(models) else 0; x = size(); time.sleep(0.2); shown = windows and os.path.exists(os.path.join(at, 'settings.txt')); wrong += odd(tree(at), OURS + LOADING) + [f for f in out.left() if not shown or 'modelkaizo' in f] + ['it goes on'] * (size() != x)  # shown: only the last of these starts comes so far that the browser opens, and what that one writes has other names
    check(not wrong and n > 2, f'a first start that is stopped {n} times leaves only what the next one goes on with ({repo}, seed {seed})', wrong)
    if repo == 'whole': return
    old, late = ([f'{x}.{e}' for e in ('gguf', 'gguf.part', 'mkp.part', 'mkp.part.plan', 'mkp.piece-7-0')] for x in ('old', 'late')); [put(os.path.join(models, x), hours=400 * (x in old)) for x in old + late]  # downloads nobody went on with
    lost = json.dumps([{'folder': models, 'model': x + '.mkp', 'files': [x + '.gguf', '../../letter.txt']} for x in ('old', 'late')]); put(os.path.join(at, 'downloads.json'), lost.encode()); put(os.path.join(models, 'mine.gguf.part'), hours=9999)
    if not windows:
        with Started(out, at) as s:
            s.me = json.loads(s.ask('POST', '/api/enter', {'code': re.findall(r'#code=(\w+)', s.words())[-1]})[1])['secret']; quiet(s); now = lambda: {x for x in os.listdir(models) if x != 'tiny.mkp'}
            for _ in range(200):
                if not now() & set(old): break
                time.sleep(0.05)
            check(now() == {*late, 'mine.gguf.part'}, 'a download that was given up goes after two weeks', now()); p = s.get('/api/place'); s.ask('POST', '/api/place', {}); check(p['again'] > 0 and now() == {'mine.gguf.part'} and not os.path.exists(os.path.join(at, 'downloads.json')), 'with the button at once, but nothing that is not ours', [p, now()])
    [os.remove(os.path.join(a, x)) for a in (models, at) for x in os.listdir(a) if re.match(r'(old|late|mine)\.|downloads', x)]
    if windows: out = Outside(os.path.join(d, 'out2'))  # from here on without the start that opens a browser: that one writes a lot into its home
    how = ('serve', os.path.join(at, 'models', 'tiny.mkp')) if windows else ('start',)
    with Started(out, at, how=how) as s:
        quiet(s); check('ダウンロード' not in s.words(), 'then it does not ask any more', s.words()); left = odd(tree(at), OURS); check(not left and not out.left(), 'nothing is left of that, and there is nothing elsewhere', left + out.left())
        for i in range(3):
            s.ask('POST', '/api/rules', {'text': f'Regel {i}'}); a = send(s, text='hallo ' * 40, files=[text(s, 'eins zwei drei')], search=True); send(s, a.id, 'weiter'); b = send(s, text='noch eine'); s.ask('POST', f'/api/chats/{b.id}', {'title': 'x'}); s.ask('DELETE', '/api/chats/' + a.id); quiet(s)
            f = text(s, 'wartet'); s.ask('POST', '/api/early', {'chat': '1-1', 'files': [f], 'text': 'a', 'options': {}}); time.sleep(rng.uniform(0, 0.1)); s.end(); s.start(); s.ask('DELETE', '/api/files/' + f); quiet(s)
        left = odd(tree(at), OURS); check(not left and not out.left() and len(s.get('/api/chats')) == 3, 'and after all one can do with a chat, with stops in between', left + out.left()); s.ask('POST', '/api/rules', {'text': ''})
        for c in s.get('/api/chats'): s.ask('DELETE', '/api/chats/' + c['id'])
        quiet(s); s.end(); left = [x for x in tree(at) if not re.fullmatch(rf'{NAME}|start\.sh|settings\.txt|models/tiny\.mkp|chats/(\.need(-own|-order)?\.json|\.start-.*)', x)]; check(not left, 'of deleted conversations nothing is left', left)

def writable(d):  # not where the program lies
    a = unpacked(os.path.join(d, 'fixed')); out = Outside(os.path.join(d, 'user')); os.chmod(a, 0o555)
    try:
        with Started(out, a, os.path.join(out.data(), 'chats')) as s: s.own(store['pack']); send(s, text='x'); quiet(s); check('書き込めない' in s.words() and sorted(os.listdir(a)) == sorted([NAME, 'start.sh']), 'where nothing can be written it goes to the folder of the user', s.words())
    finally: os.chmod(a, 0o755)

def elsewhere(d):  # which folder it is
    pack = os.path.join(d, 'one', 'models', 'tiny.mkp'); os.makedirs(os.path.dirname(pack)); shutil.copyfile(store['pack'], pack); me = secrets.token_hex(32); n = [0]
    def case(what, folder, chats, pack=None, out=None, titles=None, said=(), **more):  # one start; where its conversations are, and which
        out = out or Outside(os.path.join(d, f'o{n[0]}')); n[0] += 1
        with Started(out, folder, chats, me, **more) as s:
            if pack: s.own(pack)
            quiet(s); t = [c['title'] for c in s.get('/api/chats')]; a = send(s, text='neu'); quiet(s); w = s.words(); ok = os.path.exists(os.path.join(home(chats), a.id)) and (titles is None or t == titles) and all(x in w for x in said); check(ok, what, [t, w]); return out
    def talks(folder):  # with a conversation in it
        with Server(program, pack, folder) as s: s.me = me; s.say(text='alt', max_tokens=4); quiet(s)
    def old(folder, model, chats): talks(chats); put(os.path.join(folder, 'settings.txt'), f'# modelkaizo\r\nram=1\r\nmodel={model}\r\n'); return os.path.join(folder, 'settings.txt')
    a = unpacked(os.path.join(d, 'downloads'), start=False); put(os.path.join(a, 'letter.txt')); out = Outside(os.path.join(d, 'alone')); case('a program among other files keeps its data in the folder of the user', a, os.path.join(out.data(), 'chats'), pack, out, [], ['専用のフォルダ', out.data()]); check(sorted(os.listdir(a)) == sorted([NAME, 'letter.txt']), 'and leaves the others alone', os.listdir(a))
    shutil.copy(program, os.path.join(unpacked(os.path.join(d, 'again')), NAME)); os.remove(os.path.join(d, 'again', 'start.sh')); case('from wherever it is started', os.path.join(d, 'again'), os.path.join(out.data(), 'chats'), None, out, ['neu'])
    # As versions before this one left it.
    a = unpacked(os.path.join(d, 'cloud', 'mk')); out = Outside(os.path.join(d, 'onedrive')); m = os.path.join(out.data(), 'models'); shutil.copytree(os.path.dirname(pack), m); old(a, os.path.join(m, 'tiny.mkp'), os.path.join(m, 'chats')); os.makedirs(os.path.join(a, 'models'))
    case('OneDrive does not get to see any of it, and the old conversations are there', a, os.path.join(m, 'chats'), None, out, ['alt'], ['OneDrive'], env={'OneDrive': os.path.join(d, 'cloud')}); check(sorted(os.listdir(a)) == sorted([NAME, 'start.sh']) and 'ram=1' in open(os.path.join(out.data(), 'settings.txt')).read(), 'the settings have moved out of there', os.listdir(a))
    a = unpacked(os.path.join(d, 'old')); shutil.copytree(os.path.dirname(pack), os.path.join(a, 'models')); f = old(a, 'models/tiny.mkp', os.path.join(a, 'models', 'chats')); was = open(f, 'rb').read(); case('what lay beside the program stays there', a, os.path.join(a, 'models', 'chats'), None, None, ['alt']); check(open(f, 'rb').read() == was and not os.path.exists(os.path.join(a, 'chats')), 'as it was')
    out = Outside(os.path.join(d, 'cwd')); shutil.copytree(os.path.dirname(pack), os.path.join(out.here, 'models')); old(out.here, 'models/tiny.mkp', os.path.join(out.here, 'models', 'chats')); b = unpacked(os.path.join(d, 'other')); case('so does what lay in the folder it was started in', b, os.path.join(out.here, 'models', 'chats'), None, out, ['alt']); check(sorted(os.listdir(b)) == sorted([NAME, 'start.sh']), 'with nothing beside the program', os.listdir(b))
    a = unpacked(os.path.join(d, 'held')); f = os.path.join(a, 'settings.txt'); put(f, f'dir={d}/gone\nmodel={pack}\n'); os.chmod(f, 0)
    if not os.access(f, os.R_OK): p = Started(Outside(os.path.join(d, 'holder')), a, wait=False); p.p.wait(60); os.chmod(f, 0o600); check('ファイルを読めません' in p.words() and open(f).read() == f'dir={d}/gone\nmodel={pack}\n' and not os.path.exists(os.path.join(a, 'chats')), 'settings that cannot be read are not begun anew', p.words()); p.said.close()  # not as root, nor on Windows
    far = os.path.join(d, 'far'); shutil.copytree(os.path.dirname(pack), far); a = unpacked(os.path.join(d, 'near')); old(a, os.path.join(far, 'tiny.mkp'), os.path.join(far, 'chats')); case('and what lies beside a model elsewhere', a, os.path.join(far, 'chats'), None, None, ['alt'], [os.path.join(far, 'chats')])
    s = os.path.join(a, 'settings.txt'); x = open(s, encoding='utf-8').read(); open(s, 'w', encoding='utf-8').write(''.join(l + '\n' for l in x.splitlines() if not l.startswith('model='))+ f'model={pack}\n'); case('also with another model', a, os.path.join(far, 'chats'), None, None, ['neu', 'alt'])
    os.rename(far, far + '2'); p = Started(Outside(os.path.join(d, 'gone')), a, wait=False); p.p.wait(60); check('会話のフォルダが見つかりません' in p.words() and not os.path.exists(far), 'if that is missing it does not begin a new one', p.words()); p.said.close()

def new_folder(d):  # whoever unpacks a new version into another folder goes on with the model and the conversations he has
    me = secrets.token_hex(32); found = lambda what, at: f'前に使っていた{what}を、続けて使います: {at}\n'; none = 'モデルがありません'
    def model(at): os.makedirs(os.path.join(at, 'models')); shutil.copyfile(store['pack'], os.path.join(at, 'models', 'tiny.mkp')); return at
    def start(out, at, chats=None, *how): return Started(out, at, chats, me, ('start', *how))
    def titles(s): quiet(s); return sorted(c['title'] for c in s.get('/api/chats'))
    out = Outside(os.path.join(d, 'user')); note = os.path.join(out.home, *['.config'] * (not windows), 'modelkaizo', 'folders.json'); known = lambda: [os.path.basename(x['folder']) for x in json.load(open(note, encoding='utf-8'))]
    a = model(unpacked(os.path.join(d, 'eins', '前の modelkaizo'))); chats = os.path.join(a, 'chats')
    with start(out, a) as s: check('続けて使います' not in s.words(), 'a first start offers nothing', s.words()); send(s, text='alt'); quiet(s)
    f = os.path.join(a, 'settings.txt'); open(f, 'ab').write(b'ram=1\n'); was = os.stat(note).st_mtime_ns
    with start(out, a) as s: quiet(s)
    check(known() == [os.path.basename(a)] and os.stat(note).st_mtime_ns == was, 'the folder is remembered, and that is only written when it is another one', known()); before = {x: open(os.path.join(a, x), 'rb').read() for x in ('settings.txt', 'models/tiny.mkp')}
    b = unpacked(os.path.join(d, 'zwei', 'neu'))
    with start(out, b, chats) as s: t = titles(s); send(s, text='neu'); quiet(s); w = s.words(); check(t == ['alt'] and found('モデルと会話', a) in w and none not in w and 'ダウンロード' not in w, 'a new folder goes on with all of it by itself', [t, w])
    check(tree(b) == sorted([NAME, 'settings.txt', 'start.sh']) and 'ram=1' in open(os.path.join(b, 'settings.txt'), encoding='utf-8').read() and before == {x: open(os.path.join(a, x), 'rb').read() for x in before}, 'nothing is copied, and the settings come along', tree(b)); rest = [f for f in out.left() if not windows or 'modelkaizo' in f or os.path.exists(os.path.join(out.home, f))]; check(not rest, 'and nothing lies elsewhere', rest)  # Edge leaves files of many names among the temporary ones, where the program writes nothing
    with start(out, b, chats) as s: t = titles(s); check(t == ['alt', 'neu'] and '続けて使います' not in s.words(), 'then it is as always', [t, s.words()])
    with start(out, a) as s:
        t = titles(s); check(t == ['alt', 'neu'], 'the old folder goes on, too', t)
        p = Started(out, unpacked(os.path.join(d, 'besetzt')), chats, me, wait=False)
        for _ in range(600):
            if '動いています' in p.words(): break
            time.sleep(0.1)
        time.sleep(1); check('その窓を閉じると' in p.words() and p.p.poll() is None and tree(os.path.join(d, 'besetzt')) == sorted([NAME, 'start.sh']), 'but not both at once: the second one waits', p.words())
    for _ in range(600):
        if '準備ができました' in p.words(): break
        time.sleep(0.1)
    t = titles(p); check(t == ['alt', 'neu'], 'and begins when the first one is closed', [t, p.words()]); p.end(); p.said.close(); shutil.rmtree(os.path.join(d, 'besetzt'))
    # A program whose window has just been closed can hold the folder for a moment longer than its port. Here it holds it, and is seen on none of the ports that are looked at.
    s = start(out, b, chats); p = Started(out, b, chats, me, wait=False); time.sleep(3); waits = p.p.poll() is None and '準備ができました' not in p.words(); s.end(); s.said.close()
    for _ in range(300):
        if '準備ができました' in p.words() or p.p.poll() is not None: break
        time.sleep(0.1)
    check(waits and p.p.poll() is None and titles(p) == ['alt', 'neu'], 'opened again before the last one has ended, it waits for that', p.words()); p.end(); p.said.close()
    with start(out, b, chats) as s:
        f = text(s, 'wartet'); o = start(out, a)
        with o: quiet(o); send(o, text='zwei'); send(s, text='mit', files=[f]); quiet(s); quiet(o); t = titles(s); check(t == titles(o) == ['alt', 'mit', 'neu', 'zwei'] and any(x.endswith('/files/' + f) for x in tree(chats)), 'opened later, it takes nothing away from the new one', [t, tree(chats)])
    c = unpacked(os.path.join(d, 'drei'))
    with start(out, c, None, '--new') as s: w = s.words(); s.own(os.path.join(a, 'models', 'tiny.mkp')); t = titles(s); check(not t and '続けて使います' not in w and none in w, 'whoever does not want it says --new and begins anew', [t, w]); send(s, text='drei'); quiet(s)
    os.rename(a, a + '2'); e = unpacked(os.path.join(d, 'vier')); far = os.path.join(d, 'weit.mkp'); shutil.copyfile(store['pack'], far)
    with start(out, e, os.path.join(c, 'chats')) as s: w = s.words(); s.own(far); t = titles(s); check(t == ['drei'] and found('会話', c) in w and w.count('続けて使います') == 1 and none in w and known() == ['vier', 'drei'], 'what is gone is not offered and forgotten, and conversations without their model are there', [t, w, known()])
    for x in (c, e): shutil.rmtree(x)
    with start(out, unpacked(os.path.join(d, 'ohne'))) as s: t = titles(s); check(not t and found('モデル', far) in s.words(), 'a model that lies elsewhere is used also when the folder is gone', [t, s.words()])
    shutil.rmtree(os.path.join(d, 'ohne')); os.remove(far)
    with start(out, unpacked(os.path.join(d, 'leer'))) as s: s.own(store['pack']); t = titles(s); check(not t and '続けて使います' not in s.words() and known() == ['leer'], 'if all is gone it is a first start', [t, s.words()])
    open(note, 'w').write('{'); shutil.rmtree(os.path.join(d, 'leer'))
    with start(out, unpacked(os.path.join(d, 'kaputt'))) as s: s.own(store['pack']); check(not titles(s) and known() == ['kaputt'], 'a damaged list is no list', s.words())
    # Version 1.0.0 left no word of itself. This is how Windows unpacks its archive, and the next one.
    dl = os.path.join(d, 'Downloads'); alt = [os.path.join(dl, *x) for x in (('modelkaizo-windows', 'modelkaizo'), ('anderes', 'modelkaizo'), ('modelkaizo-x', 'y', 'z'))]
    for n, x in enumerate(alt):
        model(unpacked(x)); put(os.path.join(x, 'settings.txt'), '# modelkaizo\r\nmodel=models/tiny.mkp\r\n')
        with Server(program, store['pack'], os.path.join(x, 'models', 'chats')) as s: s.me = me; s.say(text=f'alt {n}', max_tokens=4); quiet(s)
    for n, (how, where) in enumerate(((['--new'], None), ([], os.path.join(alt[0], 'models', 'chats')))):
        out = Outside(os.path.join(d, f'user{n}')); x = unpacked(os.path.join(dl, 'modelkaizo-windows (1)', 'modelkaizo'))
        with start(out, x, where, *how) as s: t = titles(s); w = s.words(); check(t == ['alt 0'] * n and (found('モデルと会話', alt[0]) in w) == n, ('of 1.0.0 nothing is used by who says --new', 'and otherwise only what lies beside it')[n], [t, w])
        shutil.rmtree(os.path.dirname(x))

d = tempfile.mkdtemp()
try:
    store['pack'] = make(program, d, 'tiny', 'llama'); store['tiny.gguf'] = open(os.path.join(d, 'tiny.gguf'), 'rb').read(); web = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Hub); threading.Thread(target=web.serve_forever, daemon=True).start(); hub = f'http://127.0.0.1:{web.server_port}'
    check.attempt('one folder', lambda: one_folder(os.path.join(d, 'a'))); check.attempt('whole files', lambda: one_folder(os.path.join(d, 'e'), 'whole')); (windows or os.geteuid() == 0) or check.attempt('writable', lambda: writable(os.path.join(d, 'c'))); check.attempt('new folder', lambda: new_folder(os.path.join(d, 'f'))); check.attempt('elsewhere', lambda: elsewhere(os.path.join(d, 'b')))
finally: shutil.rmtree(d, ignore_errors=True)  # on Windows the browser may still write in it
sys.exit(check.bad != 0)
