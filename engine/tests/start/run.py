# The way from nothing to a running chat, as someone without a command line would go it: run.py PROGRAM
# A small web server plays the model hub. It breaks the first download off, so that it has to be continued, and one of its files is damaged.
import hashlib, http.server, json, os, re, shutil, socket, subprocess, sys, tempfile, threading, time, urllib.error, urllib.parse, urllib.request
import numpy as np, gguf
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')); from tools import at_home
from window import window
program = os.path.abspath(sys.argv[1]); here = os.path.dirname(os.path.abspath(__file__)); tiny = os.path.join(here, '..', 'tiny', 'make_tiny.py'); port = 18573; bad = 0; asked = []; files = {}; halts = []; refuses = []
sys.stdout.reconfigure(encoding='utf-8')  # what the program says is Japanese, whatever the console can show

class Hub(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a): pass
    def send(self, code, body=b'', **head):
        self.send_response(code); [self.send_header(k.replace('_', '-'), v) for k, v in {'Content-Length': len(body), **head}.items()]; self.end_headers(); self.wfile.write(body)
    def do_GET(self):
        asked.append((self.path, self.headers.get('Range'))); path = self.path.split('?')[0]
        if m := re.fullmatch('/api/models/some/(\\w+)/revision/main', path):
            broken = m[1] == 'damaged'
            return self.send(200, json.dumps({'sha': 'c0ffee', 'gated': False, 'cardData': {'license': 'mit'}, 'gguf': {'architecture': 'gpt2' if m[1] == 'unknown' else 'llama'}, 'siblings': [
                {'rfilename': n, 'size': len(b), 'lfs': {'sha256': hashlib.sha256(b + b'!' * broken).hexdigest()}} for n, b in files.items() if broken or n != 'big.gguf']}).encode())
        if path.startswith('/some/'): return self.send(302, Location='/store/' + path.split('/resolve/c0ffee/')[1])
        body = files.get(urllib.parse.unquote(path[len('/store/'):]))
        if body is None: return self.send(404)
        if any(map(os.path.exists, refuses)): return self.send(503)  # from the moment on that this file is there
        start, end = (self.headers.get('Range') or 'bytes=0-').split('=')[1].split('-'); start, end = int(start), min(len(body), int(end or len(body)) + 1); first = sum(a[0] == self.path for a in asked) == 1
        self.send_response(206 if self.headers.get('Range') else 200); self.send_header('Content-Length', end - start)
        if self.headers.get('Range'): self.send_header('Content-Range', f'bytes {start}-{end - 1}/{len(body)}')
        while halts and os.path.exists(halts[0]): time.sleep(0.05)  # what comes after this file has been made
        self.end_headers(); self.wfile.write(body[start:start + (end - start) // 2] if first else body[start:end])

def check(what, ok, text=''):
    global bad; bad += not ok; print(f'{what:62} {"ok" if ok else "FAILED"}' + ('' if ok else '\n' + text), flush=True)
def command(*more): return [program, 'start', '--port', str(port), '--ram', '1', '--ctx', '1024', '--search', 'off', '--update', 'off', *more]
def api(path, secret='1' * 64, body=None):  # status and answer
    q = urllib.request.Request(f'http://127.0.0.1:{port}/api/{path}', None if body is None else json.dumps(body).encode(), {'X-Secret': secret, 'Content-Type': 'application/json'})
    try:
        with urllib.request.urlopen(q, timeout=5) as r: return r.status, json.loads(r.read())
    except urllib.error.HTTPError as e: return e.code, e.read().decode()
def codes(text): return re.findall(rf'http://127\.0\.0\.1:{port}/#code=(\w+)', text)
def run(folder, answers, *more):  # for starts that end by themselves
    r = subprocess.run(command('--data', '.', *more), cwd=folder, input='\n'.join(answers) + '\n', capture_output=True, encoding='utf-8', timeout=120); return r.returncode, r.stdout + r.stderr
def serve(folder, answers, *more):  # returns the process once the chat answers, and what it has said
    log = open(os.path.join(folder, 'log'), 'w+', encoding='utf-8'); p = subprocess.Popen(command('--data', '.', *more), cwd=folder, stdin=subprocess.PIPE, stdout=log, stderr=log); p.stdin.write(('\n'.join(answers) + '\n').encode()); p.stdin.close()
    for _ in range(600):
        try: api('status'); break
        except OSError: time.sleep(0.1)
        if p.poll() is not None: break
    return p, open(log.name, encoding='utf-8').read()

web = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Hub); web.handle_error = lambda *a: None; threading.Thread(target=web.serve_forever, daemon=True).start(); hub = f'http://127.0.0.1:{web.server_port}'
os.environ.update(HF_ENDPOINT=hub, NO_PROXY='127.0.0.1', no_proxy='127.0.0.1')
temporary = os.environ.get('LOCALAPPDATA', '')
with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as d:
    os.environ.update(at_home(os.path.join(d, 'profile'))); one, two = os.path.join(d, 'one.gguf'), os.path.join(d, 'two.gguf'); subprocess.run([sys.executable, tiny, 'llama', one], check=True)
    w = gguf.GGUFWriter(two, 'llama'); w.add_tensor('spare.weight', np.ones((16, 64), np.float32)); w.write_header_to_file(); w.write_kv_data_to_file(); w.write_tensors_to_file(); w.close()
    files.update({'Q8/tiny model-00001-of-00002.gguf': open(one, 'rb').read(), 'Q8/tiny model-00002-of-00002.gguf': open(two, 'rb').read(), 'big.gguf': open(one, 'rb').read() * 2, 'mmproj-x.gguf': b'x'})
    home = os.path.join(d, 'はじめての モデル'); os.mkdir(home); models = os.path.join(home, 'models')
    page = hub + '/some/tiny'

    spot = os.path.join(d, 'secret name'); os.mkdir(spot); bench = [program, 'bench', '--dir', spot, '--size', '0.1']  # what this computer can do, before there is a model
    r = subprocess.run(bench, cwd=d, capture_output=True, encoding='utf-8', timeout=300); block = r.stdout.split('ここから下をコピーしてください')[-1].split('ここまで')[0]
    check('measures the computer without a model', r.returncode == 0 and all(x in block for x in ('CPU  ', 'RAM read', 'SSD  ', 'expert  ', '見込み')) and not os.listdir(spot), r.stdout + r.stderr)
    check('says nothing about the person', not any(x and x.lower() in r.stdout.lower() for x in (spot, 'secret', os.path.expanduser('~'))), r.stdout)
    p = subprocess.Popen(bench, cwd=d, stdout=subprocess.PIPE, encoding='utf-8')
    for line in p.stdout:
        if 'RAM' in line and '測っています' in line: break  # the file is there now
    p.kill(); p.wait(); p.stdout.close(); check('leaves no file when it is stopped', not os.listdir(spot), str(os.listdir(spot)))

    def begin(folder, *more):  # a start by itself, with nobody at the keyboard; what it says of its models, and the way to ask it
        p, text = serve(folder, [], *more); own = api('enter', body={'code': codes(text)[0]})[1]['secret'] if codes(text) else ''; return p, text, lambda path, body=None: api(path, own, body)
    def get(ask, name):  # as the page does it: looks at the page of a model, and loads what it offers
        r = ask('models/look', {'repo': f'{hub}/some/{name}'})[1]; return r, ask('models', {'get': {k: r[k] for k in ('repo', 'commit')} | {'path': r['files'][0]['path']}}) if r.get('knows') else None
    def through(ask):  # until nothing is being loaded any more
        for _ in range(600):
            r = ask('models')[1]
            if r.get('job', {}).get('step', 'later') == 'later': return r
            time.sleep(0.05)
    p, text, ask = begin(home)
    try:
        r = ask('status')[1]; check('a first start opens the page at once, without a model and without a question', p.poll() is None and r['none'] and '画面で選んで' in text and '入力してEnter' not in text and not os.path.exists(models) and not asked, f'{text} {r} {asked}')
        check('and offers what can be loaded', 'small' in {m['id'] for m in ask('models')[1]['shelf']}, str(ask('models')))
        r = get(ask, 'unknown')[0]; check('refuses a kind of model it does not know', not r['knows'] and 'gpt2' in r['why'], str(r))
        get(ask, 'damaged'); r = through(ask); check('throws a damaged file away', 'job' not in r and '2回' in r.get('why', '') and not [f for f in os.listdir(models) if '.' in f], str(r) + str(os.listdir(models)))
        r = get(ask, 'tiny'); check('says what it loads', r[1][0] == 200 and r[1][1]['job']['id'] == 'tiny model', str(r)); r = through(ask); check('and is through with it', r['job']['step'] == 'later' and sorted(os.listdir(models)) == ['tiny model.mkp'], str(r) + str(os.listdir(models)))
    finally: p.kill(); p.wait()
    p, text = serve(home, [])
    try:
        left = sorted(os.listdir(models)); parts = [r for a, r in asked if a == '/store/Q8/tiny%20model-00001-of-00002.gguf']
        check('downloads, converts and opens the chat', p.poll() is None and left == ['tiny model.mkp'] and sorted(os.listdir(home)) == ['chats', 'log', 'models', 'settings.txt'], f'{left} {os.listdir(home)}\n{text}')
        check('continues a download that broke off', len(parts) > 1 and parts[1].startswith(f'bytes={len(files["Q8/tiny model-00001-of-00002.gguf"]) // 2}-'), str(parts))
        code, again = run(home, []); check('a second window leads to the chat that is running', code == 0 and f'http://127.0.0.1:{port}' in again, again)
        mine = [api('enter', body={'code': c}) for c in codes(text) + codes(again)]; own = mine[0][1]['secret']; check('the links of both windows give the secret of this user', len(mine) == 2 and all(m == (200, {'secret': own, 'own': True}) for m in mine) and re.fullmatch('[0-9a-f]{64}', own), str(mine))
        check('each of them once', [api('enter', body={'code': c})[0] for c in codes(text) + codes(again)] == [403, 403]); r = api('status', own)[1]; check('the server knows whose PC it is', r['own'] and not r['shared'] and not api('status')[1]['own'], str(r))
    finally: p.kill(); p.wait()
    n = len(asked); t = time.time(); p, text = serve(home, []); check(f'the next start asks nothing ({time.time() - t:.1f} s)', p.poll() is None and len(asked) == n and '入力' not in text.split('準備ができました')[0], text); check('and leads to the same secret', api('enter', body={'code': codes(text)[0]})[1]['secret'] == own); p.kill(); p.wait()
    held = [socket.create_server(('127.0.0.1', port + i)) for i in range(10)]; port += 10; p, text = serve(home, []); port -= 10; t = time.time(); code, again = run(home, []); t = time.time() - t  # others have the usual ports, and never answer
    check(f'a second window finds the chat behind ten others ({t:.1f} s)', p.poll() is None and code == 0 and t < 10 and 'もう動いています' in again and f'http://127.0.0.1:{port + 10}/#code=' in again, text + again); p.kill(); p.wait(); [s.close() for s in held]
    other = os.path.join(d, 'other'); os.mkdir(other); os.rename(one, os.path.join(d, 'my file.gguf'))
    p, text, ask = begin(other, '--new'); mine = os.path.join(d, 'my file.gguf')
    try: r = ask('status')[1]; check('whoever wants to begin anew says so', r['none'] and '続けて使います' not in text, f'{text} {r}'); ask('models', {'own': f'"{mine}"'}); r = through(ask); check('takes a file of this computer and keeps it', r['job']['step'] == 'later' and os.path.exists(mine[:-5] + '.mkp') and os.path.exists(mine), str(r))
    finally: p.kill(); p.wait()
    p, text, ask = begin(other); check('and has it at the next start', not ask('status')[1].get('none') and ask('models')[1]['list'][-1]['used'], text); p.kill(); p.wait()
    # what lies in the folder of the models is used without a word: of several the newest. One that does not open is not tried again
    lies = os.path.join(d, 'da'); at = os.path.join(lies, 'models'); os.makedirs(at); shutil.copy(mine[:-5] + '.mkp', os.path.join(at, 'alt.mkp')); shutil.copy(mine[:-5] + '.mkp', os.path.join(at, 'neu.mkp')); os.utime(os.path.join(at, 'alt.mkp'), (1e9, 1e9))
    p, text, ask = begin(lies); check('a model that lies there is used, the newest of several', [m['id'] for m in ask('models')[1]['list'] if m['used']] == ['neu'], text); p.kill(); p.wait()
    # another folder for new ones: what lies in the first one stays in use and in sight
    disk = os.path.join(d, 'andere Platte', 'modelle'); used = lambda m: [x['id'] for x in m['list'] if x['used']]; seen = lambda m: {x['id']: os.path.dirname(x['where']) for x in m['list'] if x['whole']}
    p, text, ask = begin(lies)
    try:
        m = ask('models')[1]; check('says where models go', m['folder'] == m['usual'] == at and m['free'] > 0 and all(x['free'] >= 0 and x['at'][:2] == x['name'] for x in m['drives']), str(m))
        no = [ask('models', {'folder': x}) for x in ('modelle', os.path.join(at, 'neu.mkp'), os.path.join(at, 'neu.mkp', 'x'), '\0', *(['Q:\\modelle'] if os.name == 'nt' else ['/proc/modelle']))]; check('a folder that cannot be is refused with the reason', all(c == 400 and 'error' in r for c, r in no) and ask('models')[1]['folder'] == at, str(no))
        q = urllib.request.Request(f'http://127.0.0.1:{port}/api/models', json.dumps({'folder': disk}).encode(), {'X-Secret': '1' * 64, 'X-Relay': '1'})
        try: r = urllib.request.urlopen(q, timeout=5).status
        except urllib.error.HTTPError as e: r = e.code
        check('nobody else can choose it', r == 403 and ask('models')[1]['folder'] == at, str(r))
        c, m = ask('models', {'folder': f' "{disk}" '}); check('another folder for new ones; nothing moves, and nothing is made there yet', c == 200 and m['folder'] == disk and used(m) == ['neu'] and seen(m) == {'neu': at, 'alt': at} and not os.path.exists(os.path.dirname(disk)), str(m))
        get(ask, 'tiny'); m = through(ask); check('the next one goes there', 'job' not in m and seen(m) == {'neu': at, 'alt': at, 'tiny model': disk} and used(m) == ['neu'] and os.listdir(disk) == ['tiny model.mkp'] and sorted(os.listdir(at)) == ['alt.mkp', 'neu.mkp'], str(m)); ask('models', {'use': 'tiny model'})
    finally: p.kill(); p.wait()
    p, text, ask = begin(lies)
    try: m = ask('models')[1]; check('and is used from there', used(m) == ['tiny model'] and seen(m) == {'neu': at, 'alt': at, 'tiny model': disk} and m['folder'] == disk, str(m)); m = ask('models', {'folder': ''})[1]; check('back to the usual folder, and all are still there', m['folder'] == at and used(m) == ['tiny model'] and len(seen(m)) == 3, str(m)); ask('models', {'use': 'neu'})
    finally: p.kill(); p.wait()
    p, text, ask = begin(lies)
    try: m = ask('models')[1]; check('also when another one is in use', used(m) == ['neu'] and len(seen(m)) == 3, str(m)); m = ask('models', {'delete': 'tiny model'})[1]; check('what was loaded there can be deleted', len(seen(m)) == 2 and not os.listdir(disk), str(m))
    finally: p.kill(); p.wait()
    # a start that is stopped while it opens a model for the first time says nothing against the model: closed window, power cut
    halb = os.path.join(d, 'erst'); os.mkdir(halb); p, text, ask = begin(halb, '--new'); get(ask, 'tiny'); through(ask); p.kill(); p.wait(); told = os.path.join(halb, 'settings.txt')
    def says():  # Windows refuses to open a file in the moment in which another one takes its place
        for left in range(400, -1, -1):
            try: return open(told, encoding='utf-8').read()
            except FileNotFoundError: return ''
            except PermissionError:
                if not left: raise
                time.sleep(.005)
    def stopped():  # exactly between "this is the model" and "it works"
        p = subprocess.Popen(command('--data', '.'), cwd=halb, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL); was = says(); end = time.time() + 20
        while p.poll() is None and time.time() < end and (says() == was or 'model-trying' not in says()): pass
        p.kill(); p.wait(); return says()
    now = stopped(); check('is stopped while it opens a model for the first time', 'model-trying=1' in now and 'model=' in now, now); p, text, ask = begin(halb); r = ask('status')[1]
    check('the next start opens it all the same', not r.get('none') and 'model-trying' not in says(), f'{r} {says()}\n{text}'); p.kill(); p.wait()
    now = re.sub('(?m)^model=', 'model-try=', says()); open(told, 'w', encoding='utf-8').write(now); now = stopped(), stopped(); p, text, ask = begin(halb); r = ask('models')[1]; check('after two such starts the page opens without it, and says why', 'model-trying=2' in now[1] and ask('status')[1].get('none') and '始められなかった' in r.get('why', ''), f'{now} {r}')
    try: get(ask, 'tiny'); through(ask); p.kill(); p.wait(); p, text, ask = begin(halb); check('and one that is loaded again then is used', not ask('status')[1].get('none') and sorted(os.listdir(os.path.join(halb, 'models'))) == ['tiny model.mkp'], text + says())
    finally: p.kill(); p.wait()
    # What is stopped before the first byte of the model is there leaves nothing
    p, text, ask = begin(lies); refuses.append(os.path.join(at, 'tiny model.mkp.part.plan'))
    try:
        get(ask, 'tiny')
        for _ in range(200):
            if begun := os.path.exists(refuses[0]): break
            time.sleep(0.05)
        ask('models', {'stop': True}); m = through(ask); check('one that is stopped before anything has come leaves nothing', begun and 'job' not in m and not m.get('why') and 'tiny model' not in {x['id'] for x in m['list']} and not [x for x in os.listdir(at) if 'tiny' in x], str([begun, m, os.listdir(at)]))
    finally: refuses.clear(); p.kill(); p.wait()
    # What is being loaded stays noted, also if what is left of others is cleared away before the first piece is there
    os.environ['MK_DAY'] = '0.01'; p, text, ask = begin(lies); del os.environ['MK_DAY']; waits = os.path.join(d, 'waits'); open(waits, 'w').close(); halts.append(waits); lost = os.path.join(lies, 'downloads.json')
    try:
        get(ask, 'tiny'); time.sleep(0.5); there = sorted(os.listdir(at)); check('a download that has just begun is not forgotten', 'job' in ask('models')[1] and os.path.exists(lost), str(there)); os.remove(waits); halts.clear(); m = through(ask)
        for _ in range(100):
            if not os.path.exists(lost): break
            time.sleep(0.05)
        check('one that is through is', 'tiny model' in seen(m) and not os.path.exists(lost), str(m)); ask('models', {'delete': 'tiny model'})
    finally: p.kill(); p.wait()
    neu = os.path.join(at, 'neu.mkp'); os.remove(os.path.join(lies, 'settings.txt')); os.truncate(neu, 200); p, text, ask = begin(lies); check('one that is cut off is passed over', [m['id'] for m in ask('models')[1]['list'] if m['used']] == ['alt'], text); p.kill(); p.wait()
    os.remove(os.path.join(lies, 'settings.txt')); wrong = os.path.join(d, 'wrong.gguf'); open(wrong, 'wb').write(files['big.gguf'][:len(files['big.gguf']) // 2].replace(b'blk.0.ffn_down', b'blk.0.ffn_dawn')); os.remove(neu); subprocess.run([program, 'pack', neu, wrong], check=True, capture_output=True); code, text = run(lies, []); p, again, ask = begin(lies); r = ask('models')[1] if p.poll() is None else {}
    check('one that does not work ends one start, and the next one opens the page', code == 1 and p.poll() is None and ask('status')[1].get('none') and '始められなかった' in r.get('why', ''), f'{text}\n{again} {r}'); p.kill(); p.wait()
    # a download that was begun in the window of an earlier version, perhaps in another folder: the same files, but nothing in the settings
    half = os.path.join(d, 'halb'); far = os.path.join(d, 'weit'); os.mkdir(half); os.mkdir(far); parts = ['tiny model.mkp.part', 'tiny model.mkp.part.plan']; left = lambda model: open(os.path.join(half, 'downloads.json'), 'w', encoding='utf-8').write(json.dumps([{'folder': far, 'model': model + '.mkp', 'files': []}]))
    p, text, ask = begin(half, '--new'); at = os.path.join(half, 'models'); halts.append(os.path.join(at, parts[1])); get(ask, 'tiny')
    for _ in range(100):
        if set(parts) <= set(os.listdir(at) if os.path.exists(at) else []): break
        time.sleep(0.05)
    p.kill(); p.wait(); halts.clear(); [shutil.move(os.path.join(at, x), far) for x in os.listdir(at)]; os.remove(os.path.join(half, 'settings.txt')); left('tiny model'); p, text, ask = begin(half)
    try: r = ask('models')[1]; check('a download that was begun is spoken of', 'tiny model' in r['why'] and '続きから' in r['why'] and os.path.samefile(r['folder'], far), str(r)); plan = os.path.join(far, parts[1]); halts.append(plan); was = os.stat(plan).st_mtime_ns; r = get(ask, 'tiny'); time.sleep(1); same = os.path.exists(plan) and os.stat(plan).st_mtime_ns == was; halts.clear(); through(ask); check('and goes on with what has arrived', same and os.listdir(far) == ['tiny model.mkp'], str([same, os.listdir(far), r]))
    finally: halts.clear(); p.kill(); p.wait()
    os.remove(os.path.join(half, 'settings.txt')); os.remove(os.path.join(far, 'tiny model.mkp')); left('Qwen4-35B-A3B-abliterated-UD-Q2_K_XL'); n = len(asked); p, text, ask = begin(half); time.sleep(1); check('that of the standard model goes on by itself', any('/Qwen4-35B-A3B' in a for a, _ in asked[n:]), str(asked[n:]) + text); p.kill(); p.wait(); shutil.rmtree(half); shutil.rmtree(far)
    windows = os.name == 'nt'; name = 'start.bat' if windows else 'start.sh'
    lines = open(os.path.join(here, '..', '..', '..', 'start.bat'), 'rb').read().split(b'\r\n'); check('start.bat has only ASCII and CRLF', all(32 <= c < 127 for l in lines for c in l), str([l for l in lines if any(c < 32 or c > 126 for c in l)]))
    at = b'\r\n'.join(lines)[2113:]; check('and where cmd goes on after the file of 1.1.0, it only waits', at.startswith(b'     ') and at.split(b'\r\n')[0].strip() == b'if exist "%exe%" pause & exit /b', str(at[:99]))
    # the start file, double-clicked in a freshly unpacked folder, up to the page
    new = os.path.join(d, '新しい フォルダー'); os.mkdir(new); file = os.path.join(new, name); shutil.copy(os.path.join(here, '..', '..', '..', name), file); shutil.copy(program, os.path.join(new, 'modelkaizo' + '.exe' * windows))
    opened = os.path.join(d, 'opened')
    if not windows:  # a browser that only notes what it is asked to open
        browser = os.path.join(d, 'bin', 'xdg-open'); os.mkdir(os.path.dirname(browser)); open(browser, 'w').write(f'#!/bin/sh\necho "$1" > "{opened}"\n'); os.chmod(browser, 0o755); os.environ.update(DISPLAY=':0', PATH=os.path.dirname(browser) + ':' + os.environ['PATH'])
    options = command()[2:]; line = f'cmd /c ""{file}" {" ".join(options)}"' if windows else [file, *options]
    end, text, ok = window(line.replace(' --search', ' --new --search') if windows else [*line, '--new'], ['画面で選んで、ダウンロードできます。', '準備ができました。ブラウザの画面でお使いください。'])
    try:
        check(f'{name} leads to the page without a question', ok and not os.path.exists(os.path.join(new, 'models')) and '入力してEnter' not in text, text)
        try: got = urllib.request.urlopen(f'http://127.0.0.1:{port}/', timeout=5).read().decode()
        except OSError as e: got = str(e)
        check('the page is there', '<html' in got, got[:500])
        def asked_browser():  # what a browser was told to open
            if not windows: return open(opened).read() if os.path.exists(opened) else ''
            return subprocess.run(['powershell', '-NoProfile', '-Command', "Get-CimInstance Win32_Process | Where-Object Name -match 'edge|chrome|firefox|iexplore' | ForEach-Object CommandLine"], capture_output=True, encoding='utf-8', errors='replace').stdout
        for _ in range(100):
            if (url := f'http://127.0.0.1:{port}') in (told := asked_browser()): break
            time.sleep(0.1)
        # On Windows a real browser runs, which may have used up the code already.
        check('the browser is opened', url in told, told); check('with a code of its own', (windows and codes(told) or any(api('enter', body={'code': c})[0] == 200 for c in codes(told))) and not set(codes(told)) & set(codes(text)), told)
    finally: end(); os.environ.pop('DISPLAY', None); os.remove(os.path.join(new, 'settings.txt'))
    end, text, ok = window(line, ['続けて使います', '準備ができました。']); end(); check('or goes on with what was used last', ok and 'モデルがありません' not in text, text)
with tempfile.TemporaryDirectory(dir='.', ignore_cleanup_errors=True) as d:  # not among the temporary files, where start.bat suspects an unpacked ZIP
    d = os.path.join(os.path.abspath(d), '日本 語'); os.mkdir(d); file = os.path.join(d, name); shutil.copy(os.path.join(here, '..', '..', '..', name), file)
    def double_click(**env): r = subprocess.run(['cmd', '/c', file] if windows else [file], stdin=subprocess.DEVNULL, env=os.environ | env, capture_output=True, encoding='utf-8', errors='replace', timeout=60); return r.returncode, r.stdout + r.stderr
    code, text = double_click(HTTPS_PROXY='http://127.0.0.1:9', https_proxy='http://127.0.0.1:9'); check(f'{name} loads the program if it is missing, without a question, and says so if it cannot', (windows or code == 1) and 'ダウンロードできません' in text and 'このフォルダにありません' in text and os.listdir(d) == [name], text)
    exe = shutil.copy(program, os.path.join(d, 'modelkaizo' + '.exe' * windows))
    if windows: open(exe + ':Zone.Identifier', 'w').write('[ZoneTransfer]\nZoneId=3\n')  # as Windows marks what came from the internet
    end, text, ok = window(f'cmd /c ""{file}" --port {port} --update off"' if windows else [file, '--port', str(port), '--update', 'off'], ['準備ができました。']); end(); check(f'{name} starts the program', ok, text)
if windows:
    with tempfile.TemporaryDirectory(dir=os.path.join(temporary, 'Temp')) as d:  # where Explorer puts a file that is opened inside a ZIP
        file = os.path.join(d, name); shutil.copy(os.path.join(here, '..', '..', '..', name), file)
        code, text = double_click(); check('start.bat asks to unpack the ZIP first', code == 1 and 'すべて展開' in text and os.listdir(d) == [name], text)
sys.exit(bad != 0)
