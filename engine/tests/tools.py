# What the test scripts share: running the engine, a server with its conversations, and doing several things at once.
import base64, concurrent.futures, contextlib, json, os, random, re, secrets, socket, subprocess, sys, tempfile, threading, time, urllib.error, urllib.request
_here = os.path.dirname(os.path.abspath(__file__)); isas = ('avx512', 'avxvnni', 'avx2', 'scalar')

_cores = int(os.environ.get('JOBS') or os.cpu_count()); _free = _cores; _change = threading.Condition()
@contextlib.contextmanager
def cores(n):  # waits until so many are free: threads that have to share one make each other wait
    global _free; n = min(n, _cores)
    with _change: _change.wait_for(lambda: _free >= n); _free -= n
    try: yield
    finally:
        with _change: _free += n; _change.notify_all()
LIMIT = int(os.environ.get('RUN_LIMIT', 300))  # seconds for one run of the program
def run(program, *a, **env):
    with cores(a[a.index('--threads') + 1] if '--threads' in a else 1):
        try: r = subprocess.run([program, *map(str, a)], capture_output=True, encoding='utf-8', errors='replace', env={**os.environ, **env}, timeout=LIMIT)
        except subprocess.TimeoutExpired as e: return 'none, it still ran after ' + f'{LIMIT} s', e.stdout.decode(errors='replace') if isinstance(e.stdout, bytes) else e.stdout or ''  # bytes on Linux, text on Windows
    return r.returncode, r.stdout + r.stderr
def make(program, folder, name, arch, *how):  # packs a tiny model, see tiny/make_tiny.py
    gguf, pack = (os.path.join(folder, name + e) for e in ('.gguf', '.mkp')); how = list(how)
    for i, x in enumerate(how):  # Windows takes no more than 32,767 letters for a whole command
        if len(x) > 8000:
            with open(gguf + f'.{i}', 'w', encoding='utf-8', newline='') as f: f.write(x)
            how[i] = '@' + f.name
    subprocess.run([sys.executable, os.path.join(_here, 'tiny', 'make_tiny.py'), arch, gguf, *how], check=True)
    code, text = run(program, 'pack', pack, gguf)
    if code: raise RuntimeError(f'packing {name} failed\n{text}')
    return pack
def kernels(text): return text.split('kernels ')[-1].split(',')[0]
def written(text): return next(([int(x) for x in l.split()[1:]] for l in text.splitlines() if l.startswith('gen:')), None)

class Checks:  # one line for each; the exit code tells whether all were right
    def __init__(s): s.bad = 0
    def __call__(s, ok, what, detail=''): s.bad += not ok; print(re.sub('[0-9a-f]{24,}', lambda m: m[0][:6] + '...', f'{"ok    " if ok else "FAILED"} {what}' + ('\n' if ok else f': {detail}\n')), end='', flush=True); return ok  # in one piece, as several threads write, and without whole secrets
    def attempt(s, what, f):
        try: f(); s(True, what)
        except Exception as e: s(False, what, f'{type(e).__name__} {e}')
def at_once(work):  # runs functions side by side and yields their results in order
    with concurrent.futures.ThreadPoolExecutor(_cores) as p:
        for f in [p.submit(w) for w in work]: yield f.result()

_given = set()
def free_port():  # below those that systems give to outgoing connections, so that it stays free until the server has it, also between two starts
    while True:
        port = random.randrange(20000, 32000)
        if port in _given: continue
        _given.add(port)
        with socket.socket() as x:
            try: x.bind(('127.0.0.1', port)); return port
            except OSError: pass
def at_home(folder): return {'XDG_CONFIG_HOME': folder, 'XDG_DATA_HOME': folder, 'LOCALAPPDATA': folder}  # a profile for tests, not that of who runs them
class Server:  # me: the secret of the browser it plays
    def __init__(s, program, pack, folder, *a, threads=1, env={}):
        s.port = free_port(); s.said = tempfile.TemporaryFile('w+', encoding='utf-8', errors='replace')
        s.how = [program, 'serve', pack, '--ram', '1', '--port', str(s.port), '--dir', folder, '--threads', str(threads), '--update', 'off', *a]; s.profile = tempfile.TemporaryDirectory(ignore_cleanup_errors=True); s.env = {**os.environ, **at_home(s.profile.name), **env}; s.me = secrets.token_hex(32); s.chats = folder; s.start()
    def start(s):
        s.p = subprocess.Popen(s.how, stdout=s.said, stderr=s.said, env=s.env)
        for _ in range(1500):
            try: socket.create_connection(('127.0.0.1', s.port), 0.05).close(); s.get('/api/status'); return  # Windows takes 2 s to say that nobody listens
            except OSError: time.sleep(0.02)
            if s.p.poll() is not None: break
        s.end(); raise RuntimeError('the server does not answer: ' + s.words())
    def end(s): s.p.kill(); s.p.wait()
    def words(s): s.said.seek(0); return s.said.read()
    def __enter__(s): return s
    def __exit__(s, *_): s.end(); s.said.close(); s.profile.cleanup()
    def ask(s, method, path, body=None, head={}, timeout=60):  # status code and answer
        data = body if body is None or isinstance(body, bytes) else json.dumps(body).encode()
        q = urllib.request.Request(f'http://127.0.0.1:{s.port}{path}', data, {'X-Secret': s.me, **({'Content-Type': 'application/json'} if data is not None else {}), **head}, method=method)
        try:
            with urllib.request.urlopen(q, timeout=timeout) as r: return r.status, r.read()
        except urllib.error.HTTPError as e: return e.code, e.read()
    def get(s, path): return json.loads(s.ask('GET', path)[1])
    def stop(s, id=''): return s.ask('POST', '/api/stop', {'chat': id})
    def events(s, id='', text='', again=False, key='', new=False, **options):  # as they come
        return s.listen('/api/send', {'chat': id, 'text': text, 'again': again, 'key': key, 'new': new, 'options': {'temperature': 0, **options}})
    def live(s, id): return s.listen(f'/api/chats/{id}/live')  # of the answer that is being written there
    def listen(s, path, body=None):
        q = urllib.request.Request(f'http://127.0.0.1:{s.port}{path}', None if body is None else json.dumps(body).encode(), {'Content-Type': 'application/json', 'X-Secret': s.me})
        try: r = urllib.request.urlopen(q, timeout=60)
        except urllib.error.HTTPError as e: raise RuntimeError(json.loads(e.read())['error']) from None
        with r:
            for l in r:
                if l.startswith(b'data: '): yield json.loads(l[6:])
    def say(s, id='', text='', **options):  # the whole answer
        e = list(s.events(id, text, **options))
        if e[-1]['type'] != 'done':
            try: s.p.wait(0 if e[-1].get('message') else 5)  # Windows closes the connections of a program that broke before it says that it ended
            except subprocess.TimeoutExpired: pass
            raise RuntimeError(e[-1].get('message') or f'nothing after {e[-1]}' + (f', the server still runs: {s.words()}' if s.p.poll() is None else f', the server ended with {s.p.returncode}: {s.words()}'))
        return Answer(e)
def home(folder): return next(os.path.join(folder, x) for x in os.listdir(folder) if re.fullmatch('[0-9a-f]{32}', x))  # of the only person who has conversations there
class Answer:
    def __init__(s, e): s.events = e; s.id = e[0]['id']; s.done = e[-1]; s.text, s.thought = (''.join(x['delta'] for x in e if x['type'] == t) for t in ('text', 'think'))
    def all(s, kind): return [x for x in s.events if x['type'] == kind]

# Which files there may be with the conversations, of a program that is at rest.
ID, OWNER, START = '[0-9a-z-]{1,40}', '[0-9a-f]{32}', r'\.start-[0-9a-f]{16}/(state|memory\.(kv|rec))'
CHATS = [rf'{OWNER}/{ID}/(chat\.json|tokens|work|agent|state-\d+|memory\.(kv|rec)|files/{ID}(\.seen)?)', rf'{OWNER}/(\.rules|\.notes|\.notes-index/[^/]+|\.notes-undo/([0-9a-f]{{20}}|own)|\.files/{ID}(\.seen)?|{START})', START, r'\.need(-own|-order)?\.json']

def tree(d): return sorted(os.path.relpath(os.path.join(a, x), d).replace(os.sep, '/') for a, _, files in os.walk(d) for x in files)
def folders(d): return sorted(os.path.relpath(os.path.join(a, x), d).replace(os.sep, '/') for a, dirs, _ in os.walk(d) for x in dirs)
def odd(names, allowed): return [x for x in names if not any(re.fullmatch(a, x) for a in allowed)]
def quiet(s, within=60):  # until nothing is being read, written or deleted
    t = time.time(); d = s.chats
    while s.get('/api/status')['busy'] or os.path.exists(os.path.join(d, '.gone')):
        if time.time() - t > within: raise RuntimeError('still busy')
        time.sleep(0.02)
    time.sleep(0.1); t = time.time()  # what an answer leaves is stored after it, under another name until all of it is written
    while any(re.search(r'\.(tmp|begun)$', x) for x in tree(d)) and time.time() - t < 30: time.sleep(0.05)
def put(path, data=b'x', hours=0):
    os.makedirs(os.path.dirname(path), exist_ok=True); open(path, 'wb').write(data if isinstance(data, bytes) else data.encode())
    if hours: os.utime(path, (time.time() - hours * 3600,) * 2)
def age(folder, hours):
    for a, dirs, files in os.walk(folder, topdown=False): [os.utime(os.path.join(a, x), (time.time() - hours * 3600,) * 2) for x in dirs + files]
def picture(s, w=64): return json.loads(s.ask('POST', '/api/files', {'kind': 'image', 'name': 'p.png', 'size': 9, 'width': w, 'height': w, 'rgb': base64.b64encode(bytes(w * w * 3)).decode(), 'view': 'data:image/jpeg;base64,AAAA'})[1])['id']
def text(s, x): return json.loads(s.ask('POST', '/api/files', {'name': 'a.txt', 'text': x})[1])['id']
def send(s, id='', text='', files=(), new=False, **options): return Answer(list(s.listen('/api/send', {'chat': id, 'text': text, 'files': list(files), 'new': new, 'options': {'temperature': 0, 'max_tokens': 24, **options}})))
def close(p):  # ends a program that was started in a group of its own, with all that it has started
    for i in range(8):  # on Windows taskkill can leave it running when a child of it, such as the look for graphics cards, ends in that very moment
        if p.poll() is not None: return
        if os.name != 'nt': os.killpg(p.pid, 9); return
        r = subprocess.run(['taskkill', '/T', '/F', '/PID', str(p.pid)], capture_output=True)
        try: p.wait(5)
        except subprocess.TimeoutExpired: print('taskkill left it running:', r.returncode, (r.stdout + r.stderr).decode(errors='replace').strip(), flush=True)
