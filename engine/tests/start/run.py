# The way from nothing to a running chat, as someone without a command line would go it: run.py PROGRAM
# A small web server plays the model hub. It breaks the first download off, so that it has to be continued, and one of its files is damaged.
import hashlib, http.server, json, os, re, shutil, socket, subprocess, sys, tempfile, threading, time, urllib.error, urllib.parse, urllib.request
import numpy as np, gguf
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')); from tools import at_home
from window import window
program = os.path.abspath(sys.argv[1]); here = os.path.dirname(os.path.abspath(__file__)); tiny = os.path.join(here, '..', 'tiny', 'make_tiny.py'); port = 18573; bad = 0; asked = []; files = {}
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
        start, end = (self.headers.get('Range') or 'bytes=0-').split('=')[1].split('-'); start, end = int(start), min(len(body), int(end or len(body)) + 1); first = sum(a[0] == self.path for a in asked) == 1
        self.send_response(206 if self.headers.get('Range') else 200); self.send_header('Content-Length', end - start)
        if self.headers.get('Range'): self.send_header('Content-Range', f'bytes {start}-{end - 1}/{len(body)}')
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
def serve(folder, answers):  # returns the process once the chat answers, and what it has said
    log = open(os.path.join(folder, 'log'), 'w+', encoding='utf-8'); p = subprocess.Popen(command('--data', '.'), cwd=folder, stdin=subprocess.PIPE, stdout=log, stderr=log); p.stdin.write(('\n'.join(answers) + '\n').encode()); p.stdin.close()
    for _ in range(600):
        try: api('status'); break
        except OSError: time.sleep(0.1)
        if p.poll() is not None: break
    return p, open(log.name, encoding='utf-8').read()

web = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Hub); threading.Thread(target=web.serve_forever, daemon=True).start(); hub = f'http://127.0.0.1:{web.server_port}'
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

    code, text = run(home, ['2', page, '', 'n']); check('asks before it downloads', code == 1 and 'ダウンロードを始めますか' in text and '大きさ' in text and not os.path.exists(models) and not any('/store/' in a[0] for a in asked), text)
    code, text = run(home, ['2', hub + '/some/unknown']); check('refuses a kind of model it does not know', code == 1 and 'gpt2' in text, text)
    code, text = run(home, ['2', hub + '/some/damaged', '2', '', 'y']); check('throws a damaged file away', code == 1 and '2回とも' in text and not os.listdir(models), text)
    p, text = serve(home, ['2', page, '', 'ｙ'])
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
    p, text = serve(other, ['n', '2', f'"{os.path.join(d, "my file.gguf")}"', 'y']); check('takes a file of this computer and keeps it', p.poll() is None and text.count('これを使いますか?') == 1 and os.path.exists(os.path.join(d, 'my file.mkp')) and os.path.exists(os.path.join(d, 'my file.gguf')), text); p.kill(); p.wait()
    windows = os.name == 'nt'; name = 'start.bat' if windows else 'start.sh'
    lines = open(os.path.join(here, '..', '..', '..', 'start.bat'), 'rb').read().split(b'\r\n'); check('start.bat has only ASCII and CRLF', all(32 <= c < 127 for l in lines for c in l), str([l for l in lines if any(c < 32 or c > 126 for c in l)]))
    at = b'\r\n'.join(lines)[2113:]; check('and where cmd goes on after the file of 1.1.0, it only waits', at.startswith(b'     ') and at.split(b'\r\n')[0].strip() == b'if exist "%exe%" pause & exit /b', str(at[:99]))
    # the start file, double-clicked in a freshly unpacked folder, up to the page
    new = os.path.join(d, '新しい フォルダー'); os.mkdir(new); file = os.path.join(new, name); shutil.copy(os.path.join(here, '..', '..', '..', name), file); shutil.copy(program, os.path.join(new, 'modelkaizo' + '.exe' * windows))
    opened = os.path.join(d, 'opened')
    if not windows:  # a browser that only notes what it is asked to open
        browser = os.path.join(d, 'bin', 'xdg-open'); os.mkdir(os.path.dirname(browser)); open(browser, 'w').write(f'#!/bin/sh\necho "$1" > "{opened}"\n'); os.chmod(browser, 0o755); os.environ.update(DISPLAY=':0', PATH=os.path.dirname(browser) + ':' + os.environ['PATH'])
    options = command()[2:]; line = f'cmd /c ""{file}" {" ".join(options)}"' if windows else [file, *options]
    end, text, ok = window(line, ['my file.mkp。これを使いますか?', 'n', 'はじめての モデル。これを使いますか?', 'いいえ', 'どのモデルを使いますか?', '２', 'ファイルの場所(.gguf、.mkp)を入力してEnter:', page, 'モデルを置く場所', 'モデル置き場', 'ダウンロードを始めますか?', 'ｙ', '準備ができました。ブラウザの画面でお使いください。'])
    try:
        check(f'{name} leads through the questions to the chat', ok and os.path.exists(os.path.join(new, 'モデル置き場', 'tiny model.mkp')), text)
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
    finally: end(); os.environ.pop('DISPLAY', None)
with tempfile.TemporaryDirectory(dir='.', ignore_cleanup_errors=True) as d:  # not among the temporary files, where start.bat suspects an unpacked ZIP
    d = os.path.join(os.path.abspath(d), '日本 語'); os.mkdir(d); file = os.path.join(d, name); shutil.copy(os.path.join(here, '..', '..', '..', name), file)
    def double_click(answers): r = subprocess.run(['cmd', '/c', file] if windows else [file], input=answers, capture_output=True, encoding='utf-8', errors='replace', timeout=60); return r.returncode, r.stdout + r.stderr
    code, text = double_click('n\n'); check(f'{name} asks before it downloads the program', code == 1 and 'このフォルダにありません' in text and os.listdir(d) == [name], text)
    exe = shutil.copy(program, os.path.join(d, 'modelkaizo' + '.exe' * windows))
    if windows: open(exe + ':Zone.Identifier', 'w').write('[ZoneTransfer]\nZoneId=3\n')  # as Windows marks what came from the internet
    code, text = double_click('9\n'); check(f'{name} starts the program', 'どのモデルを使いますか' in text and '1から2まで' in text, text)
if windows:
    with tempfile.TemporaryDirectory(dir=os.path.join(temporary, 'Temp')) as d:  # where Explorer puts a file that is opened inside a ZIP
        file = os.path.join(d, name); shutil.copy(os.path.join(here, '..', '..', '..', name), file)
        code, text = double_click('\n'); check('start.bat asks to unpack the ZIP first', code == 1 and 'すべて展開' in text and os.listdir(d) == [name], text)
sys.exit(bad != 0)
