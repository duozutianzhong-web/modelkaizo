# phases.py PROGRAM: where the time of tiny/kill.py goes, in milliseconds
import os, socket, statistics as st, subprocess, sys, tempfile, time
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'engine', 'tests'))
from tools import *
program = os.path.abspath(sys.argv[1]); seen = {}; now = time.perf_counter
def took(what, t): seen.setdefault(what, []).append((now() - t) * 1000)
def knock(port):
    t = now(); c = socket.socket()
    try: c.connect(('127.0.0.1', port)); took('connect: open port', t); return True
    except OSError: took('connect: closed port', t); return False
    finally: c.close()
for _ in range(5): knock(free_port())
for _ in range(20): t = now(); subprocess.run([program, 'help'], capture_output=True); took('process: help, start to end', t)
with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as d:
    for arch in ('qwen4exp', 'glm5-next', 'qwen35', 'llama'):
        pack = make(program, d, arch, arch); folder = os.path.join(d, 'chats-' + arch); port = free_port(); id = ''
        for i in range(12):
            t = now(); p = subprocess.Popen([program, 'serve', pack, '--ram', '1', '--port', str(port), '--dir', folder, '--threads', '1', '--ctx', '4096', '--search', 'off'], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL); took('start: the process exists', t)
            while b'http://' not in p.stdout.readline(): pass
            took('start: it listens', t); knock(port)
            s = Server.__new__(Server); s.p = p; s.port = port; t = now(); s.get('/api/status'); took('first request', t)
            t = now(); first = None; e = []
            for x in s.events(id, f'question {i} ' + ' '.join(f'w{k * i % 997}' for k in range(20)), max_tokens=60):
                e.append(x)
                if first is None and x['type'] in ('text', 'think'): first = now(); took(f'{arch}: question to first token', t)
            took(f'{arch}: question to the end', t); done = e[-1]; id = e[0]['id']; seen.setdefault(f'{arch}: of that reading', []).append(done['read_seconds'] * 1000); seen.setdefault(f'{arch}: of that writing', []).append(done['seconds'] * 1000)
            t = now(); s.get('/api/chats/' + id); took('reading the conversation', t)
            t = now(); p.kill(); p.wait(); took('kill and wait', t); p.stdout.close()
        # and as the test starts it
        for _ in range(3):
            t = now(); s = Server(program, pack, folder, '--ctx', '4096', '--search', 'off'); took('Server.start of tools.py', t); s.end(); s.said.close()
for what, v in seen.items(): print(f'PHASE {what:36} median {st.median(v):8.1f}  least {min(v):8.1f}  most {max(v):8.1f}  n {len(v)}')
