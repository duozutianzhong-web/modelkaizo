# The way from nothing to a running chat, as someone without a command line would go it: run.py PROGRAM
# A small web server plays the model hub. It breaks the first download off, so that it has to be continued, and one of its files is damaged.
import hashlib, http.server, json, os, re, subprocess, sys, tempfile, threading, time, urllib.parse, urllib.request
import numpy as np, gguf
program = os.path.abspath(sys.argv[1]); here = os.path.dirname(os.path.abspath(__file__)); tiny = os.path.join(here, '..', 'tiny', 'make_tiny.py'); port = 18573; bad = 0; asked = []; files = {}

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
        start = int((self.headers.get('Range') or 'bytes=0-').split('=')[1].split('-')[0]); first = sum(a[0] == self.path for a in asked) == 1
        self.send_response(206 if start else 200); self.send_header('Content-Length', len(body) - start)
        if start: self.send_header('Content-Range', f'bytes {start}-{len(body) - 1}/{len(body)}')
        self.end_headers(); self.wfile.write(body[start:start + (len(body) - start) // 2] if first else body[start:])

def check(what, ok, text=''):
    global bad; bad += not ok; print(f'{what:62} {"ok" if ok else "FAILED"}' + ('' if ok else '\n' + text), flush=True)
def command(*more): return [program, 'start', '--port', str(port), '--ram', '1', '--ctx', '1024', '--search', 'off', *more]
def run(folder, answers, *more):  # for starts that end by themselves
    r = subprocess.run(command(*more), cwd=folder, input='\n'.join(answers) + '\n', capture_output=True, encoding='utf-8', timeout=120); return r.returncode, r.stdout + r.stderr
def serve(folder, answers):  # returns the process once the chat answers, and what it has said
    log = open(os.path.join(folder, 'log'), 'w+', encoding='utf-8'); p = subprocess.Popen(command(), cwd=folder, stdin=subprocess.PIPE, stdout=log, stderr=log); p.stdin.write(('\n'.join(answers) + '\n').encode()); p.stdin.close()
    for _ in range(600):
        try: urllib.request.urlopen(f'http://127.0.0.1:{port}/api/status', timeout=5).read(); break
        except OSError: time.sleep(0.1)
        if p.poll() is not None: break
    return p, open(log.name, encoding='utf-8').read()

web = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Hub); threading.Thread(target=web.serve_forever, daemon=True).start(); hub = f'http://127.0.0.1:{web.server_port}'
os.environ.update(HF_ENDPOINT=hub, NO_PROXY='127.0.0.1', no_proxy='127.0.0.1')
with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as d:
    one, two = os.path.join(d, 'one.gguf'), os.path.join(d, 'two.gguf'); subprocess.run([sys.executable, tiny, 'llama', one], check=True)
    w = gguf.GGUFWriter(two, 'llama'); w.add_tensor('spare.weight', np.ones((16, 64), np.float32)); w.write_header_to_file(); w.write_kv_data_to_file(); w.write_tensors_to_file(); w.close()
    files.update({'Q8/tiny model-00001-of-00002.gguf': open(one, 'rb').read(), 'Q8/tiny model-00002-of-00002.gguf': open(two, 'rb').read(), 'big.gguf': open(one, 'rb').read() * 2, 'mmproj-x.gguf': b'x'})
    home = os.path.join(d, 'はじめての モデル'); os.mkdir(home); models = os.path.join(home, 'models')
    page = hub + '/some/tiny'

    code, text = run(home, ['2', page, '', 'n']); check('asks before it downloads', code == 1 and 'ダウンロードを始めますか' in text and '大きさ' in text and not os.listdir(models) and not any('/store/' in a[0] for a in asked), text)
    code, text = run(home, ['2', hub + '/some/unknown']); check('refuses a kind of model it does not know', code == 1 and 'gpt2' in text, text)
    code, text = run(home, ['2', hub + '/some/damaged', '2', '', 'y']); check('throws a damaged file away', code == 1 and '2回とも' in text and not os.listdir(models), text)
    p, text = serve(home, ['2', page, '', 'ｙ'])
    try:
        left = sorted(os.listdir(models)); parts = [r for a, r in asked if a == '/store/Q8/tiny%20model-00001-of-00002.gguf']
        check('downloads, converts and opens the chat', p.poll() is None and left == ['chats', 'tiny model.mkp'], f'{left}\n{text}')
        check('continues a download that broke off', len(parts) == 2 and parts[1] == f'bytes={len(files["Q8/tiny model-00001-of-00002.gguf"]) // 2}-', str(parts))
        code, text = run(home, []); check('a second window leads to the chat that is running', code == 0 and f'http://127.0.0.1:{port}' in text, text)
    finally: p.kill(); p.wait()
    n = len(asked); t = time.time(); p, text = serve(home, []); check(f'the next start asks nothing ({time.time() - t:.1f} s)', p.poll() is None and len(asked) == n and '入力' not in text.split('準備ができました')[0], text); p.kill(); p.wait()
    other = os.path.join(d, 'other'); os.mkdir(other); os.rename(one, os.path.join(d, 'my file.gguf'))
    p, text = serve(other, ['2', f'"{os.path.join(d, "my file.gguf")}"', 'y']); check('takes a file of this computer and keeps it', p.poll() is None and os.path.exists(os.path.join(d, 'my file.mkp')) and os.path.exists(os.path.join(d, 'my file.gguf')), text); p.kill(); p.wait()
sys.exit(bad != 0)
