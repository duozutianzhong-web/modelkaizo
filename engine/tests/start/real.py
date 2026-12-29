# The standard models as they are, for real.yml: real.py TRIAL FOLDER, with the program that `modelkaizo_trial` makes. It loads the one with 2 bits,
# talks, deletes it, loads the one with 8 bits, goes on with the same conversation and looks at a picture. 91GB from the net; 64GB of room.
# real.py TRIAL FOLDER ID does it with one other model of the shelf: loads it, talks, goes on, and deletes it.
import base64, http.client, json, os, re, shutil, subprocess, sys, threading, time
import psutil
sys.stdout.reconfigure(encoding='utf-8', line_buffering=True); windows = os.name == 'nt'; root = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..'); start = time.time(); PORT = 18231; me = '1' * 64
d = os.path.join(os.path.abspath(sys.argv[2]), 'modelkaizo'); os.makedirs(d); exe = os.path.join(d, 'modelkaizo' + '.exe' * windows); shutil.copy(sys.argv[1], exe); shutil.copy(os.path.join(root, 'start.bat' if windows else 'start.sh'), d); log = open(d + '.log', 'w+', encoding='utf-8', errors='replace')
p = subprocess.Popen([exe, 'start', '--port', str(PORT), '--ram', '5', '--search', 'off'], cwd=d, stdin=subprocess.DEVNULL, stdout=log, stderr=subprocess.STDOUT, env=os.environ | {'BROWSER': 'true'})
peak = 0
def watch():
    global peak
    while True:
        try: peak = max([peak] + [x.memory_info().rss for x in [psutil.Process(p.pid), *psutil.Process(p.pid).children(recursive=True)]])
        except psutil.Error: pass
        time.sleep(0.2)
def said(): log.seek(0); return log.read()[-1500:]
def tell(*a): print(f'{time.time() - start:6.0f} s', *a, f'| peak {peak / 1e9:.2f} GB, free {shutil.disk_usage(d).free / 1e9:.1f} GB')
def ask(method, path, body=None):
    c = http.client.HTTPConnection('127.0.0.1', PORT, timeout=1800)
    try: c.request(method, path, None if body is None else json.dumps(body), {'X-Secret': me, 'Content-Type': 'application/json'}); r = c.getresponse(); b = r.read()
    finally: c.close()
    if r.status != 200: raise SystemExit(f'{method} {path}: {r.status} {b[:500]} {said()}')
    return b
def wait(ok, minutes, path='/api/status'):
    end = time.time() + 60 * minutes; r = None; shown = time.time()
    while time.time() < end and p.poll() is None:
        try:
            r = json.loads(ask('GET', path))
            if ok(r): return r
            if (r.get('job') or {}).get('why'): raise SystemExit(f'{r["job"]} {said()}')
        except (OSError, http.client.HTTPException): pass
        if time.time() > shown + 60: shown = time.time(); tell('...', (r or {}).get('job'), (r or {}).get('eyes'))
        time.sleep(0.5)
    raise SystemExit(f'not within {minutes} minutes: {r} {said()}')
ready = lambda s: not s.get('none') and not s['preparing'] and not s.get('job')
def say(what, text, tokens=80, **q):
    a = [json.loads(l[6:]) for l in ask('POST', '/api/send', {'text': text, 'options': {'max_tokens': tokens, 'temperature': 0, 'effort': 'none'}, **q}).split(b'\n\n') if l.startswith(b'data: ')]; end = a[-1]; words = ''.join(x.get('delta') or '' for x in a if x['type'] == 'text')
    rate = lambda n, s: round(end.get(n, 0) / max(end.get(s, 0), 1e-9), 2); tell(what, end['type'], f'{rate("tokens", "seconds")} tokens/s, read {end.get("read_tokens")} at {rate("read_tokens", "read_seconds")}/s', repr(words))
    if end['type'] != 'done' or len(set(words)) < 6 or '\ufffd' in words: raise SystemExit(f'{what}: no answer {end} {said()}')
    return a[0].get('id')
def models(): return {m['id']: m for m in json.loads(ask('GET', '/api/models'))['list']}

threading.Thread(target=watch, daemon=True).start(); tell('begin')
try:
    end = time.time() + 300
    while not (code := re.findall(r'#code=(\w+)', said())):
        if p.poll() is not None or time.time() > end: raise SystemExit(said())
        time.sleep(1)
    me = json.loads(ask('POST', '/api/enter', {'code': code[-1]}))['secret']; wait(lambda s: s.get('none'), 1); tell('without a model: open')
    if len(sys.argv) > 3:
        its = sys.argv[3]; ask('POST', '/api/models', {'load': its}); wait(ready, 60); tell(f'{its}: loaded and open'); id = say('first', '私の犬の名前はポチです。覚えておいてください。')
        say('goes on', '私の犬の名前は何ですか?', chat=id); say('text', '虹はなぜ見えるのですか?'); say('code', 'Pythonで、リストの中央値を返す関数を書いてください。', 120); m = models()[its]
        if not (m['whole'] and m['used'] and m['ours']): raise SystemExit(f'the list is wrong: {m}')
        ask('POST', '/api/models', {'delete': its}); wait(lambda s: s.get('none'), 5); tell('deleted'); m = models().get(its, {})
        if m.get('there') or m.get('part') or len(json.loads(ask('GET', '/api/chats/' + id))['messages']) != 4: raise SystemExit(f'not deleted, or the conversation is not there: {m}')
        raise SystemExit(0)
    ask('POST', '/api/models', {'load': 'small'}); wait(ready, 50); tell('2 bits: loaded and open'); id = say('2 bits', '私の犬の名前はポチです。覚えておいてください。')
    ask('POST', '/api/models', {'delete': 'small'}); wait(lambda s: s.get('none'), 5); old = json.loads(ask('GET', '/api/chats/' + id))['messages']; m = models(); tell('2 bits: deleted')
    if len(old) != 2 or m['small']['there'] or m['small']['part']: raise SystemExit(f'not deleted, or the conversation is not there: {old} {m}')
    ask('POST', '/api/models', {'load': 'large'}); wait(lambda s: ready(s) and (s.get('other') or {}).get('now') == 1, 60); tell('8 bits: loaded and open')
    say('8 bits, goes on', '私の犬の名前は何ですか?', chat=id); say('8 bits, text', '虹はなぜ見えるのですか?'); say('8 bits, code', 'Pythonで、リストの中央値を返す関数を書いてください。', 120)
    if models()['eyes']['whole']: ask('POST', '/api/models', {'delete': 'eyes'}); wait(lambda s: not s.get('images') and ready(s), 10); tell('pictures: deleted')
    ask('POST', '/api/models', {'load': 'eyes'}); wait(lambda s: s.get('images') and ready(s), 20); tell('pictures: loaded'); w = h = 224; rgb = b''.join(bytes((220, 30, 30) if (x - 112) ** 2 + (y - 112) ** 2 < 6400 else (255, 255, 255)) for y in range(h) for x in range(w))
    f = json.loads(ask('POST', '/api/files', {'name': 'red.png', 'kind': 'image', 'width': w, 'height': h, 'rgb': base64.b64encode(rgb).decode(), 'view': 'data:image/jpeg;base64,/9k='})); say('8 bits, picture', 'この画像には何が写っていますか?', files=[f['id']])
    m = models(); tell('end')
    if not (m['large']['whole'] and m['large']['used'] and m['eyes']['whole']) or m['small']['there']: raise SystemExit(f'the list is wrong: {m}')
finally:
    for at, _, names in os.walk(d): [print(f'{os.path.getsize(os.path.join(at, n)):>12}', os.path.relpath(os.path.join(at, n), d)) for n in names]
    try: all = psutil.Process(p.pid).children(recursive=True)
    except psutil.Error: all = []
    p.kill(); [x.kill() for x in all if x.is_running()]
