# Temporary: where the time of an answer goes on Windows. times.py patch | times.py TRIAL LABEL FOLDER COUNT
import os, sys, time
if sys.argv[1] == 'patch':
    f = 'engine/src/platform.cpp'; s = open(f, encoding='utf-8', newline='').read()
    def sub(a, b): global s; assert s.count(a) == 1, (a, s.count(a)); s = s.replace(a, b)
    lap = ('static void lap(const char* what, const std::string& path, double t0) { const double d = now_s() - t0; if (d > 0.02) { std::fprintf(stderr, "LAP %.3f %s %s\\n", d, what, path.substr(path.find_last_of("/\\\\") + 1).c_str()); std::fflush(stderr); } }\n')
    sub('void File::sync() { if (!FlushFileBuffers(h_)) fail("write", path_); }', lap + 'void File::sync() { const double t0 = now_s(); if (!FlushFileBuffers(h_)) fail("write", path_); lap("sync", path_, t0); }')
    sub('void replace_file(const std::string& from, const std::string& to, int patience) {\n    // Anyone', 'static void replace_(const std::string& from, const std::string& to, int patience);\nvoid replace_file(const std::string& from, const std::string& to, int patience) { const double t0 = now_s(); replace_(from, to, patience); lap("rename", to, t0); }\nstatic void replace_(const std::string& from, const std::string& to, int patience) {\n    // Anyone')
    open(f, 'w', encoding='utf-8', newline='').write(s); sys.exit()
trial, label, where, count = os.path.abspath(sys.argv[1]), sys.argv[2], sys.argv[3], int(sys.argv[4]); here = os.path.abspath('engine/tests/start/update.py')
sys.argv = [here, trial]; __file__ = here; exec(open(here, encoding='utf-8').read().split('\nos.environ.update(NO_PROXY')[0])
os.environ.update(NO_PROXY='127.0.0.1', no_proxy='127.0.0.1'); os.makedirs(where, exist_ok=True)
with tempfile.TemporaryDirectory(dir=where, ignore_cleanup_errors=True) as d:
    ts = []
    for i in range(20):
        p = os.path.join(d, 'x'); f = open(p, 'wb'); f.write(b'x' * 4096); f.flush(); t = time.time(); os.fsync(f.fileno()); ts.append(time.time() - t); f.close()
    print(f'{label}: 4 KB safe on the disk: middle {sorted(ts)[10] * 1000:.1f} ms, worst {max(ts) * 1000:.0f} ms')
    whole = os.path.join(d, NAME); open(whole, 'wb').write(trial if isinstance(trial, bytes) else open(trial, 'rb').read()); os.chmod(whole, 0o755); PACKS = {'tiny': make(whole, d, 'tiny', 'llama')}
    def one(n):
        out = []; r, p = new(os.path.join(d, str(n)))
        def ask(what, **q):
            at = p.log.seek(0, 2); t = time.time(); c = http.client.HTTPConnection('127.0.0.1', p.port, timeout=120); c.request('POST', '/api/send', json.dumps({'options': {'max_tokens': 8, 'temperature': 0}, **q}), {'X-Secret': p.me, 'Content-Type': 'application/json'}); a = c.getresponse(); head = time.time() - t; first = last = None; id = None
            while l := a.readline():
                if l.startswith(b'data:'):
                    e = json.loads(l[6:]); id = id or e.get('id')
                    if 'delta' in e: first = first or time.time() - t; last = time.time() - t
            whole = time.time() - t; p.log.seek(at); laps = [x[4:] for x in p.log.read().splitlines() if x.startswith('LAP')]; sums = sum(float(x.split()[0]) for x in laps)
            out.append(f'{label} #{n} {what}: answer begins {head:.2f}, first word {first or -1:.2f}, last word {last or -1:.2f}, end {whole:.2f} s; safe writes and renames {sums:.2f} s: ' + '; '.join(laps)); return id
        t = time.time()
        with p.start():
            out.append(f'{label} #{n} start to status {time.time() - t:.2f} s'); id = ask('1st', text='one two'); ask('2nd', chat=id, text='three') if id else None; ask('new chat', text='four five'); t = time.time(); p.install(); p.wait(lambda s: s['version'] == '1.1.0', 200); out.append(f'{label} #{n} update {time.time() - t:.2f} s'); ask('1st after the update', text='six'); ask('2nd after the update', text='seven')
        return out
    _ask = one
    for o in at_once([lambda n=n: one(n) for n in range(count)]): print('\n'.join(o), flush=True)
