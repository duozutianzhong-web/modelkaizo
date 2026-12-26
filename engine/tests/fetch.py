# Making the model while its files arrive, from a small web server that plays the model hub and has its moods: fetch.py PROGRAM
# The model must be, byte for byte, the one that `pack` makes of the same files, whatever happens on the way.
import functools, hashlib, http.server, json, os, random, re, shutil, struct, subprocess, sys, tempfile, threading, time, urllib.parse
here = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, here)
import numpy as np, gguf
from tools import *
program = os.path.abspath(sys.argv[1]); fetch = os.path.join(os.path.dirname(program), 'fetch' + '.exe' * (os.name == 'nt')); check = Checks(); known = json.load(open(os.path.join(here, 'tiny', 'expected.json')))['models']

class Repo:  # files: name -> bytes. mood(repo, name, first, last) may change what is sent: bytes, or a status
    def __init__(s, files, sums=True, mood=None, ranges=True, slow=0): s.files, s.sums, s.mood, s.ranges, s.slow, s.asked, s.sent, s.visits = dict(files), sums, mood, ranges, slow, [], 0, 0
repos = {}
@functools.lru_cache(None)
def sha(b): return hashlib.sha256(b).hexdigest()
class Hub(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a): pass
    def head(self, code, n, **h): self.send_response(code); [self.send_header(k.replace('_', '-'), v) for k, v in {'Content-Length': n, **h}.items()]; self.end_headers()
    def do_GET(self):
        try: self.answer()
        except OSError: pass  # hung up
    def answer(self):
        w = urllib.parse.unquote(self.path.split('?')[0]).split('/'); r = repos.get(w[4] if w[1] == 'api' else w[2])
        if w[1] == 'api':
            b = json.dumps({'sha': 'c0ffee', 'siblings': [{'rfilename': n, 'size': len(b), **({'lfs': {'sha256': r.sums[n] if type(r.sums) is dict else hashlib.sha256(b).hexdigest()}} if r.sums else {})} for n, b in r.files.items()]}).encode()
            self.head(200, len(b)); return self.wfile.write(b)
        name = '/'.join(w[5:]) if w[1] == 'some' else '/'.join(w[3:]); b = r.files[name]; tag = {'X_Linked_ETag': f'"{sha(b)}"'} if not r.sums else {}
        if w[1] == 'some': r.visits += 1; self.head(302, 1054, Location=f'/store/{w[2]}/{urllib.parse.quote(name)}?visit={r.visits}', **tag); return self.wfile.write(b' ' * 1054)
        m = re.fullmatch(r'bytes=(\d+)-(\d*)', self.headers.get('Range') or ''); a, e = (int(m[1]), min(len(b), int(m[2] or len(b)) + 1)) if m and r.ranges else (0, len(b))
        r.asked.append((name, a, e)); part = b[a:e]; got = r.mood(r, name, a, e) if r.mood else None
        if type(got) is int: return self.head(got, 0)
        self.head(206 if m and r.ranges else 200, e - a, ETag=f'"store-{sha(b)}"', **({'Content_Range': f'bytes {a}-{e - 1}/{len(b)}'} if m and r.ranges else {}))
        part = part if got is None else got
        for i in range(0, len(part), 65536):
            self.wfile.write(part[i:i + 65536]); r.sent += len(part[i:i + 65536])
            if r.slow: time.sleep(r.slow * 65536 / len(b))
web = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Hub); web.daemon_threads = True; threading.Thread(target=web.serve_forever, daemon=True).start()
os.environ.update(HF_ENDPOINT=f'http://127.0.0.1:{web.server_port}', NO_PROXY='127.0.0.1', no_proxy='127.0.0.1')

def split(path, apart):  # the same model in two files, with these tensors in the second
    b = open(path, 'rb').read(); g = gguf.GGUFReader(path); kv = b[24:g.tensors[0].field.offset]; out = []
    for mine in ([t for t in g.tensors if t.name not in apart], [t for t in g.tensors if t.name in apart]):
        first = not out; h = b'GGUF' + struct.pack('<IQQ', 3, len(mine), len(g.fields) - 3 if first else 0) + kv * first; data = b''
        for t in mine: n = t.name.encode(); h += struct.pack('<Q', len(n)) + n + struct.pack('<I', len(t.shape)) + b''.join(struct.pack('<Q', int(x)) for x in t.shape) + struct.pack('<IQ', int(t.tensor_type), len(data)); data += t.data.tobytes(); data += bytes(-len(data) % 32)
        out.append(h + bytes(-len(h) % 32) + data)
    return out
def large(path):  # much more than a header, mostly 8-bit matrices
    w = gguf.GGUFWriter(path, 'llama'); r = np.random.default_rng(6); w.add_block_count(3); w.add_uint32('llama.expert_count', 6); w.add_token_list([b'a', b'b']); w.add_tokenizer_model('llama')
    q8 = lambda *s: r.integers(0, 256, (*s[:-1], s[-1] // 32 * 34), np.uint8); w.add_tensor('token_embd.weight', q8(2000, 512), raw_dtype=gguf.GGMLQuantizationType.Q8_0); w.add_tensor('output_norm.weight', np.ones(512, np.float32))
    for l in range(3):
        for n, *s in (('attn_q', 1500, 512), ('ffn_down_exps', 6, 512, 256), ('ffn_gate_exps', 6, 150, 512), ('ffn_up_exps', 6, 150, 512)): w.add_tensor(f'blk.{l}.{n}.weight', q8(*s), raw_dtype=gguf.GGMLQuantizationType.Q8_0)
    w.write_header_to_file(); w.write_kv_data_to_file(); w.write_tensors_to_file(); w.close()
def mixed(path, fits):  # float matrices of every kind; those named 'late' fit into bfloat16 only at their beginning
    w = gguf.GGUFWriter(path, 'llama'); r = np.random.default_rng(5); w.add_block_count(1); w.add_uint32('llama.expert_count', 5); w.add_token_list([b'a', b'b']); w.add_tokenizer_model('llama')
    f16 = lambda *s: r.standard_normal(s).astype(np.float16); f32 = lambda *s: r.standard_normal(s).astype(np.float32); b16 = lambda x: (x.astype(np.float32).view(np.uint32) & 0xffff0000).view(np.float32)
    late = b16(f32(400, 300)); late[-1, -1] = 1 / 3; later = b16(f32(300, 500)).astype(np.float16); later[-3, 7] = 1.0009765625
    for n, x in (('token_embd.weight', f16(333, 256)), ('output_norm.weight', f32(256)), ('blk.0.exact.weight', b16(f32(77, 260))), ('blk.0.exact16.weight', b16(f16(130, 300)).astype(np.float16)), ('blk.0.wide.weight', f16(35, 70000)), ('blk.0.ffn_down_exps.weight', f32(5, 256, 40)), ('blk.0.ffn_up_exps.weight', f16(5, 40, 256)), ('blk.0.ffn_gate_exps.weight', b16(f32(5, 40, 256))),
                 *([] if fits else [('blk.0.late.weight', late), ('blk.0.later.weight', later)])): w.add_tensor(n, x)
    w.write_header_to_file(); w.write_kv_data_to_file(); w.write_tensors_to_file(); w.close(); return open(path, 'rb').read()

with tempfile.TemporaryDirectory(prefix='mk 取得 ', ignore_cleanup_errors=True) as d:
    count = 0
    def folder(): global count; count += 1; f = os.path.join(d, f'to {count}'); os.mkdir(f); return f
    def truth(files):  # as it has been done all along
        f = folder(); [open(os.path.join(f, n), 'wb').write(b) for n, b in files.items()]; code, text = run(program, 'pack', os.path.join(f, 'x.mkp'), *(os.path.join(f, n) for n in files))
        if code: raise RuntimeError(text)
        b = open(os.path.join(f, 'x.mkp'), 'rb').read(); shutil.rmtree(f); return b
    def start(repo, f, piece): return subprocess.Popen([fetch, os.environ['HF_ENDPOINT'] + '/some/' + repo, f, str(piece)], stdout=subprocess.PIPE, encoding='utf-8')
    def end(p): text = p.stdout.read(); p.stdout.close(); return p.wait(), text
    def right(what, repo, f, want, piece, left=(), also=lambda text: True):
        code, text = end(start(repo, f, piece)); model = os.path.join(f, 'm.mkp'); is_ = open(model, 'rb').read() if os.path.exists(model) else b''
        return check(not code and is_ == want and sorted(os.listdir(f)) == sorted(['m.mkp', *left]) and also(text), what, f'{text}\n{len(is_)} bytes, {len(want)} expected; {os.listdir(f)}')

    def tiny(arch):
        g = os.path.join(d, arch + '.gguf'); subprocess.run([sys.executable, os.path.join(here, 'tiny', 'make_tiny.py'), arch, g], check=True); names = [t.name for t in gguf.GGUFReader(g).tensors]
        apart = [n for n in names if n == 'per_layer_token_embd.weight'] if arch == 'qwen4exp' else names[5:40:2] if arch in ('llama', 'qwen35') else []; b = split(g, apart) if apart else [open(g, 'rb').read()]
        files = dict(zip(('m-00001-of-00002.gguf', 'm-00002-of-00002.gguf') if apart else ('m.gguf',), b)); return arch, files, truth(files)
    made = {}
    for arch, files, want in at_once([lambda a=a: tiny(a) for a in known]):
        made[arch] = files, want, [n for n in files if n.encode() in want]  # the last: a file with a table that the model reads from there
        repos[arch] = Repo(files); piece = random.Random(arch).choice([30000, 100000, 700000]); f = folder(); right(f'{arch}, {len(files)} file(s), pieces of {piece}', arch, f, want, piece, made[arch][2]); shutil.rmtree(f)
    check(made['qwen4exp'][2] == ['m-00002-of-00002.gguf'], 'a table that stays in its own file')

    # What goes wrong with connections and files
    large(os.path.join(d, 'large.gguf')); files = dict(zip(made['llama'][0], split(os.path.join(d, 'large.gguf'), ['output_norm.weight', 'blk.0.attn_q.weight', 'blk.1.ffn_up_exps.weight', 'blk.2.ffn_gate_exps.weight']))); want = truth(files); size = sum(map(len, files.values())); rng = random.Random(7); biggest = max(files, key=lambda n: len(files[n]))
    def moody(r, name, a, e): x = rng.random(); return 503 if x < 0.05 else r.files[name][a:a + (e - a) // 2] if x < 0.2 else None  # refusals, and answers that break off
    r = repos['moody'] = Repo(files, mood=moody); right('connections that break', 'moody', folder(), want, 200000, also=lambda t: 'waiting' in t and r.sent < size + (3 << 20))
    repos['whole'] = Repo(files, ranges=False); right('a server without ranges', 'whole', folder(), want, 100000, also=lambda t: 'converting' in t)
    def wrong(times):
        seen = [0]
        def mood(r, name, a, e):
            at = len(r.files[name]) - 50000
            if name == biggest and a <= at < e and seen[0] < times: seen[0] += 1; b = bytearray(r.files[name][a:e]); b[at - a] ^= 1; return bytes(b)
        return mood
    repos['once'] = Repo(files, mood=wrong(1)); right('a damaged file is loaded again', 'once', folder(), want, 100000, also=lambda t: 'broken' in t)
    repos['always'] = Repo(files, mood=wrong(99)); f = folder(); code, text = end(start('always', f, 100000)); check(code == 1 and '2回とも' in text and not os.listdir(f), 'one that stays damaged is not used', f'{text}\n{os.listdir(f)}')
    later = {n: b[:-50000] + bytes(x ^ 1 for x in b[-50000:-40000]) + b[-40000:] for n, b in files.items()}; wanted = truth(later)
    def renewed(r, name, a, e):  # another file in the middle of the work; the hub gives no checksums, so only its mark tells
        if len(r.asked) == 15: r.files = later
    repos['renewed'] = Repo(files, sums=False, mood=renewed); right('a file that changes on the server', 'renewed', folder(), wanted, 100000, also=lambda t: 'changed' in t)
    def expires(r, name, a, e): return 403 if len(r.asked) % 20 == 0 else None  # so that the hub must be asked again
    r = repos['expires'] = Repo(files, mood=expires); right('an address that is good for a while', 'expires', folder(), want, 100000, also=lambda t: 'waiting' not in t and 4 < r.visits < 20 < len(r.asked))
    repos['marked'] = Repo(files, sums=False); right('files without checksums', 'marked', folder(), want, 100000)

    # Sudden ends
    def until(repo, f, piece, enough):  # kills it once the server has sent so much, or the step has come
        p = start(repo, f, piece); r = repos[repo]
        if type(enough) is str:
            for l in p.stdout:
                if l.startswith(enough): break
        else:
            while p.poll() is None and r.sent < enough: time.sleep(0.002)
        p.kill(); return end(p)
    r = repos['slow'] = Repo(files, slow=3); f = folder(); kills = 0; model = os.path.join(f, 'm.mkp')
    while kills < 12 and not os.path.exists(model):
        until('slow', f, 60000, r.sent + (0 if os.path.exists(model + '.part') else 2 << 20) + rng.randrange(size // 8)); kills += 1
        if kills % 3 == 0 and os.path.exists(model + '.part'):  # as if the power had failed while the last note was written
            with open(model + '.part', 'r+b') as x: b = x.read(4096); at = max((1024, 2048), key=lambda i: struct.unpack('<Q', b[i + 8:i + 16])[0]); x.seek(at + 100); x.write(b'\xff' * 60)
        if os.path.exists(model + '.part') and open(model + '.part', 'rb').read(8) != b'MKPART01': check(False, 'a part looks whole')
    r.slow = 0; right(f'{kills} kills', 'slow', f, want, 60000, also=lambda t: r.sent < size * 1.1 + kills * 6 * 60000 + (3 << 20))
    g = os.path.join(d, 'qwen4exp.gguf'); tabled = dict(zip(made['llama'][0], split(g, [t.name for t in gguf.GGUFReader(g).tensors][3:]))); wants = truth(tabled); left = ['m-00002-of-00002.gguf']; r = repos['table'] = Repo(tabled, slow=4); f = folder(); until('table', f, 200000, 6 << 20); part = os.path.join(f, left[0] + '.part'); there = os.path.getsize(part) if os.path.exists(part) else 0
    was = r.sent; r.slow = 0; right('a stop while the file with the table is loaded', 'table', f, wants, 200000, left, also=lambda t: there > 1 << 20 and r.sent - was < sum(map(len, tabled.values())) - there + (1 << 20))
    r = repos['other'] = Repo(files, slow=1); f = folder(); until('other', f, 60000, size // 2); half = r.sent; code, text = run(program, 'eval', os.path.join(f, 'm.mkp.part'), '--ids', __file__); check('not finished' in text and half < size, 'half a model is not opened', text)
    repos['other'] = Repo(later); right('new files after a stop', 'other', f, wanted, 60000)
    r = repos['last'] = Repo(files); f = folder(); until('last', f, 100000, 'checking'); r.asked.clear(); model = os.path.join(f, 'm.mkp')
    if os.path.exists(model + '.part'): plan = open(model + '.part.plan', 'rb').read(); right('a stop at the very end', 'last', f, want, 100000, also=lambda t: not r.asked); os.rename(model, model + '.part'); open(model + '.part.plan', 'wb').write(plan); right('a stop before it got its name', 'last', f, want, 100000, also=lambda t: not r.asked)
    f = folder(); part = files[biggest]; open(os.path.join(f, biggest + '.part'), 'wb').write(part[:len(part) // 2]); r = repos['earlier'] = Repo(files); right('goes on with an earlier download of the whole file', 'earlier', f, want, 100000, also=lambda t: r.sent < size - len(part) // 2 + (3 << 19))

    # Float matrices, of which only the end may show how they are stored
    for fits in (True, False): b = {'m.gguf': mixed(os.path.join(d, 'mixed.gguf'), fits)}; r = repos[f'mixed{fits}'] = Repo(b); right('float matrices' + ('' if fits else ', some of them exact only at their beginning'), f'mixed{fits}', folder(), truth(b), 100000, also=lambda t: fits == (r.sent < len(b['m.gguf']) + (2 << 20)))

    # A model that no disk has room for
    class Endless(bytes):
        def __len__(s): return 1 << 46
    names = [(f'blk.0.m{i}.weight', 1 << 20, 1 << 20) for i in range(60)] + [('token_embd.weight', 256, 2)]; h = b''; off = 0; s_ = lambda t: struct.pack('<Q', len(t)) + t.encode()
    kv = [s_('general.architecture') + struct.pack('<I', 8) + s_('llama'), s_('llama.block_count') + struct.pack('<II', 4, 1), s_('tokenizer.ggml.tokens') + struct.pack('<IIQ', 9, 8, 2) + s_('a') + s_('b')]
    for n, w, rows in names: h += s_(n) + struct.pack('<IQQIQ', 2, w, rows, 8, off); off += w * rows // 32 * 34
    b = b'GGUF' + struct.pack('<IQQ', 3, len(names), len(kv)) + b''.join(kv) + h; repos['huge'] = Repo({'m.gguf': Endless(b + bytes((1 << 20) - len(b)))}, sums={'m.gguf': '0' * 64}); f = folder(); code, text = end(start('huge', f, 100000))
    check(code == 1 and '空きが足りません' in text and not os.listdir(f) and repos['huge'].sent <= 1 << 20, 'a disk that is too small', f'{text}\n{os.listdir(f)}')
    if os.name != 'nt' and all(map(shutil.which, ('wget', 'sh', 'head'))):
        tools = os.path.join(d, 'tools'); os.mkdir(tools); [os.symlink(shutil.which(x), os.path.join(tools, x)) for x in ('wget', 'sh', 'head')]; path = os.environ['PATH']; os.environ['PATH'] = tools
        try: repos['wget'] = Repo(files, mood=moody); right('wget instead of curl', 'wget', folder(), want, 200000, also=lambda t: 'converting' not in t)
        finally: os.environ['PATH'] = path
sys.exit(check.bad != 0)
