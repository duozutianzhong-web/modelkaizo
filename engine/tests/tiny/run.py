# End-to-end check without a real model: run.py PROGRAM
# Packs random tiny models, compares what they write with the tokens llama.cpp gave for the same files (expected.json), on every
# instruction set this machine has, and runs the engine's self-test on each. Then chats beyond the memory's capacity, with a restart,
# and packs a model that comes in two files.
import json, os, subprocess, sys, tempfile, time, urllib.request
here = os.path.dirname(os.path.abspath(__file__)); program = os.path.abspath(sys.argv[1]); known = json.load(open(os.path.join(here, 'expected.json'))); bad = 0
def run(*a, **env):
    r = subprocess.run([program, *a], capture_output=True, encoding='utf-8', errors='replace', env={**os.environ, **env}); return r.returncode, r.stdout + r.stderr
def chat(pack, folder, port=20000 + os.getpid() % 10000):  # several may run at the same time
    def start(*ctx):
        p = subprocess.Popen([program, 'serve', pack, '--ram', '1', *ctx, '--port', str(port), '--dir', folder], stdout=subprocess.DEVNULL)
        for _ in range(100):
            try: urllib.request.urlopen(f'http://127.0.0.1:{port}/api/status', timeout=5).read(); return p
            except OSError: time.sleep(0.1)
        p.kill(); raise RuntimeError('the server does not answer')
    def say(id, text):
        q = urllib.request.Request(f'http://127.0.0.1:{port}/api/send', json.dumps({'chat': id, 'text': text, 'options': {'temperature': 0, 'max_tokens': 20}}).encode(), {'Content-Type': 'application/json'})
        e = [json.loads(l[6:]) for l in urllib.request.urlopen(q, timeout=60) if l.startswith(b'data: ')]
        if e[-1]['type'] != 'done': raise RuntimeError(str(e[-1]))
        return e
    p = start('--ctx', '1024')
    try:
        id = ''
        for i in range(12):
            e = say(id, (f'The password of room {i} is heron{i * 37}. ' if i < 3 else '') + ' '.join(f'w{(i * 91 + k * k) % 997}' for k in range(60))); id = e[0]['id']
            if i == 8: p.kill(); p.wait(); p = start('--ctx', '1024')
        e = say(id, 'What is the password of room 1?'); texts = [t for x in e if x['type'] == 'recalled' for t in x['texts']]
        if e[-1]['total'] <= e[-1]['used']: raise RuntimeError(f'nothing was dropped: {e[-1]}')
        if not any('heron37' in t for t in texts): raise RuntimeError(f'the passage was not found: {texts}')
        p.kill(); p.wait(); p = start(); say('', 'Without a given length there must be room as well.')
    finally: p.kill(); p.wait()
with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as d:
    ids = os.path.join(d, 'ids.txt'); open(ids, 'w').write(' '.join(map(str, known['prompt'])))
    part, parts = (int(x) for x in (sys.argv[2] if len(sys.argv) > 2 else '1/1').split('/'))  # 2/3: the second third of the models
    for arch, want in list(known['models'].items())[part - 1::parts]:
        gguf, pack = (os.path.join(d, arch + e) for e in ('.gguf', '.mkp')); subprocess.run([sys.executable, os.path.join(here, 'make_tiny.py'), arch, gguf], check=True)
        code, text = run('pack', pack, gguf)
        if code: print(f'{arch}: packing failed\n{text}'); bad += 1; continue
        seen = set()
        for isa in ('avx512', 'avxvnni', 'avx2', 'scalar'):
            code, text = run('eval', pack, '--ids', ids, '--gen', str(len(want) + 1), '--ram', '1', '--ctx', '1024', MK_ISA=isa)
            got = [l.split()[1:len(want) + 1] for l in text.splitlines() if l.startswith('gen:')]; used = text.split('kernels ')[-1].split(',')[0]
            if used in seen: continue
            seen.add(used); ok = code == 0 and got and list(map(int, got[0])) == want; bad += not ok; print(f'{arch:12} {used:8} {"ok" if ok else "FAILED"}' + ('' if ok else f' (exit {code})\n{text}'), flush=True)
        code, text = run('selftest', pack, '--ids', ids, '--dir', d, '--ram', '1'); bad += code != 0; print(f'{arch:12} selftest {"ok" if code == 0 else "FAILED"}' + ('' if code == 0 else f' (exit {code})\n{text}'), flush=True)
        if arch == 'glm5-next':
            whole = open(pack, 'rb').read(); make = lambda part: (f := os.path.join(d, part + '.gguf'), subprocess.run([sys.executable, os.path.join(here, 'make_tiny.py'), arch, f, part], check=True))[0]
            main, ahead, odd = make('main'), make('ahead'), make('no-tail')
            for name, files in (('main+ahead', (main, ahead)), ('ahead+main', (ahead, main))):
                code, text = run('pack', os.path.join(d, 'two.mkp'), *files); ok = code == 0 and open(os.path.join(d, 'two.mkp'), 'rb').read() == whole; bad += not ok; print(f'{arch:12} {name} {"ok" if ok else "FAILED: not the same model"}', flush=True)
            code, text = run('pack', os.path.join(d, 'odd.mkp'), odd); ok = code == 1 and 'latest tokens' in text; bad += not ok; print(f'{arch:12} refusal  {"ok" if ok else "FAILED"}', flush=True)
        if arch in ('glm5-next', 'llama'):
            try: chat(pack, os.path.join(d, 'chats-' + arch)); print(f'{arch:12} chat     ok', flush=True)
            except Exception as e: bad += 1; print(f'{arch:12} chat     FAILED: {e!r}', flush=True)
sys.exit(bad != 0)
