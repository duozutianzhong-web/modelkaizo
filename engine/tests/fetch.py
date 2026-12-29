# Making the model while its files arrive, from a small web server that plays the model hub and has its moods: fetch.py PROGRAM
# The model must be, byte for byte, the one that `pack` makes of the same files, whatever happens on the way.
import concurrent.futures, functools, hashlib, http.server, json, os, random, re, shutil, struct, subprocess, sys, tempfile, threading, time, urllib.parse
here = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, here)
import numpy as np, gguf
from tools import *
sys.path.insert(0, os.path.join(here, 'tiny')); from blocks import blocks
program = os.path.abspath(sys.argv[1]); fetch = os.path.join(os.path.dirname(program), 'fetch' + '.exe' * (os.name == 'nt')); repack = os.path.join(os.path.dirname(program), 'repack' + '.exe' * (os.name == 'nt')); check = Checks(); known = json.load(open(os.path.join(here, 'tiny', 'expected.json')))['models']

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
        name = '/'.join(w[5:]) if w[1] == 'some' else '/'.join(w[3:]); b = r.files.get(name)
        if b is None: return self.head(404, 0)
        tag = {'X_Linked_ETag': f'"{sha(b)}"'} if not r.sums else {}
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
def large(path, dense=[]):  # much more than a header, mostly 8-bit matrices. dense: what the experts have instead, in turn
    w = gguf.GGUFWriter(path, 'llama'); r = np.random.default_rng(6); w.add_block_count(3); w.add_uint32('llama.expert_count', 6); w.add_token_list([b'a', b'b']); w.add_tokenizer_model('llama')
    q8 = lambda *s: r.integers(0, 256, (*s[:-1], s[-1] // 32 * 34), np.uint8); w.add_tensor('token_embd.weight', q8(2000, 512), raw_dtype=gguf.GGMLQuantizationType.Q8_0); w.add_tensor('output_norm.weight', np.ones(512, np.float32))
    for l in range(3):
        for n, *s in (('attn_q', 1500, 512), ('ffn_down_exps', 6, 512, 256), ('ffn_gate_exps', 6, 150, 512), ('ffn_up_exps', 6, 150, 512)): t = gguf.GGMLQuantizationType[dense[len(n) % len(dense)] if dense and 'exps' in n else 'Q8_0']; w.add_tensor(f'blk.{l}.{n}.weight', blocks(r, t, s, 1) if dense and 'exps' in n else q8(*s), raw_dtype=t)
    w.write_header_to_file(); w.write_kv_data_to_file(); w.write_tensors_to_file(); w.close()
def mixed(path, fits):  # float matrices of every kind; those named 'late' fit into bfloat16 only at their beginning
    w = gguf.GGUFWriter(path, 'llama'); r = np.random.default_rng(5); w.add_block_count(1); w.add_uint32('llama.expert_count', 5); w.add_token_list([b'a', b'b']); w.add_tokenizer_model('llama')
    f16 = lambda *s: r.standard_normal(s).astype(np.float16); f32 = lambda *s: r.standard_normal(s).astype(np.float32); b16 = lambda x: (x.astype(np.float32).view(np.uint32) & 0xffff0000).view(np.float32)
    late = b16(f32(400, 300)); late[-1, -1] = 1 / 3; later = b16(f32(300, 500)).astype(np.float16); later[-3, 7] = 1.0009765625
    for n, x in (('token_embd.weight', f16(333, 256)), ('output_norm.weight', f32(256)), ('blk.0.exact.weight', b16(f32(77, 260))), ('blk.0.exact16.weight', b16(f16(130, 300)).astype(np.float16)), ('blk.0.wide.weight', f16(35, 70000)), ('blk.0.ffn_down_exps.weight', f32(5, 256, 40)), ('blk.0.ffn_up_exps.weight', f16(5, 40, 256)), ('blk.0.ffn_gate_exps.weight', b16(f32(5, 40, 256))),
                 *([] if fits else [('blk.0.late.weight', late), ('blk.0.later.weight', later)])): w.add_tensor(n, x)
    w.write_header_to_file(); w.write_kv_data_to_file(); w.write_tensors_to_file(); w.close(); return open(path, 'rb').read()

with tempfile.TemporaryDirectory(prefix='mk 取得 ', ignore_cleanup_errors=True) as d:
    count = 0; ours = {}  # repos with a list of our own experts
    def folder(): global count; count += 1; f = os.path.join(d, f'to {count}'); os.mkdir(f); return f
    def truth(files):  # as it has been done all along
        f = folder(); [open(os.path.join(f, n), 'wb').write(b) for n, b in files.items()]; code, text = run(program, 'pack', os.path.join(f, 'x.mkp'), *(os.path.join(f, n) for n in files))
        if code: raise RuntimeError(text)
        b = open(os.path.join(f, 'x.mkp'), 'rb').read(); shutil.rmtree(f); return b
    def start(repo, f, piece): return subprocess.Popen([fetch, os.environ['HF_ENDPOINT'] + ('/store/' + repo + '/list.json' if repo in ours else '/some/' + repo), f, str(piece)], stdout=subprocess.PIPE, encoding='utf-8')
    def end(p): text = p.stdout.read(); p.stdout.close(); return p.wait(), text
    def right(what, repo, f, want, piece, left=(), also=lambda text: True):
        name = ours.get(repo, 'm') + '.mkp'; code, text = end(start(repo, f, piece)); model = os.path.join(f, name); is_ = open(model, 'rb').read() if os.path.exists(model) else b''
        return check(not code and is_ == want and sorted(os.listdir(f)) == sorted([name, *left]) and also(text), what, f'{text}\n{len(is_)} bytes, {len(want)} expected; {os.listdir(f)}')

    slowly = concurrent.futures.ThreadPoolExecutor(8); waits = []  # the cases in which the connections break mostly wait, so they run beside all else
    def aside(*a, **k): waits.append(slowly.submit(right, *a, **k)); return waits[-1]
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
    r = repos['moody'] = Repo(files, mood=moody); aside('connections that break', 'moody', folder(), want, 200000, also=lambda t, r=r: 'waiting' in t and r.sent < size + (3 << 20))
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
    def settled(r):  # what was sent, once the server has noticed that nobody listens any more: on a busy machine that takes a while
        n = -1
        while n != r.sent: n = r.sent; time.sleep(0.5)
        return n
    r = repos['slow'] = Repo(files, slow=3); f = folder(); kills = 0; model = os.path.join(f, 'm.mkp')
    while kills < 12 and not os.path.exists(model):
        until('slow', f, 60000, r.sent + (0 if os.path.exists(model + '.part') else 2 << 20) + rng.randrange(size // 8)); kills += 1
        if kills % 3 == 0 and os.path.exists(model + '.part'):  # as if the power had failed while the last note was written
            with open(model + '.part', 'r+b') as x: b = x.read(4096); at = max((1024, 2048), key=lambda i: struct.unpack('<Q', b[i + 8:i + 16])[0]); x.seek(at + 100); x.write(b'\xff' * 60)
        if os.path.exists(model + '.part') and open(model + '.part', 'rb').read(8) != b'MKPART01': check(False, 'a part looks whole')
    r.slow = 0; right(f'{kills} kills', 'slow', f, want, 60000, also=lambda t: r.sent < size * 1.1 + kills * 6 * 60000 + (3 << 20))
    g = os.path.join(d, 'qwen4exp.gguf'); tabled = dict(zip(made['llama'][0], split(g, [t.name for t in gguf.GGUFReader(g).tensors][3:]))); wants = truth(tabled); left = ['m-00002-of-00002.gguf']; r = repos['table'] = Repo(tabled, slow=4); f = folder(); until('table', f, 200000, 6 << 20); part = os.path.join(f, left[0] + '.part'); there = os.path.getsize(part) if os.path.exists(part) else 0
    was = settled(r); r.slow = 0; kept = lambda t: int(re.search(r'before (\d+) of', t)[1])  # what it goes on from by its own word
    right('a stop while the file with the table is loaded', 'table', f, wants, 200000, left, also=lambda t: there > 1 << 20 and there - kept(t) < 1 << 20 and r.sent - was < sum(map(len, tabled.values())) - kept(t) + (1 << 20))
    r = repos['other'] = Repo(files, slow=1); f = folder(); until('other', f, 60000, size // 2); half = r.sent; code, text = run(program, 'eval', os.path.join(f, 'm.mkp.part'), '--ids', __file__); check('not finished' in text and half < size, 'half a model is not opened', text)
    repos['other'] = Repo(later); right('new files after a stop', 'other', f, wanted, 60000)
    r = repos['last'] = Repo(files); f = folder(); until('last', f, 100000, 'checking'); r.asked.clear(); model = os.path.join(f, 'm.mkp')
    if os.path.exists(model + '.part'): plan = open(model + '.part.plan', 'rb').read(); right('a stop at the very end', 'last', f, want, 100000, also=lambda t: not r.asked); os.rename(model, model + '.part'); open(model + '.part.plan', 'wb').write(plan); right('a stop before it got its name', 'last', f, want, 100000, also=lambda t: not r.asked)
    f = folder(); part = files[biggest]; open(os.path.join(f, biggest + '.part'), 'wb').write(part[:len(part) // 2]); r = repos['earlier'] = Repo(files); right('goes on with an earlier download of the whole file', 'earlier', f, want, 100000, also=lambda t: r.sent < size - len(part) // 2 + (3 << 19))

    # Float matrices, of which only the end may show how they are stored
    for fits in (True, False): b = {'m.gguf': mixed(os.path.join(d, 'mixed.gguf'), fits)}; r = repos[f'mixed{fits}'] = Repo(b); right('float matrices' + ('' if fits else ', some of them exact only at their beginning'), f'mixed{fits}', folder(), truth(b), 100000, also=lambda t: fits == (r.sent < len(b['m.gguf']) + (2 << 20)))

    # Some layers with experts of our own: the original is read without theirs. The list comes from make/list.py, the experts are any numbers
    def heads(b):  # of a file with experts: whose each matrix is, its part, its kind and its bytes
        at = 0
        while at < len(b): n, = struct.unpack_from('<Q', b, at + 32); yield struct.unpack_from('<i', b, at + 24)[0], b[at + 240:at + 320].rstrip(b'\0').decode().split('.')[2], b[at + 8], b[at + 320:at + 320 + n]; at += 320 + n
    def own(arch, layers, small={}, today={}):  # small: of some layers, the experts that get the smaller `down`; today: of others, those that stay as they are, the last one by name. -> the original, what lies next to the list, and the model
        original, plain, left = made[arch]; f = folder(); repos['plain'] = Repo(original); open(os.path.join(f, 'plain.mkp'), 'wb').write(plain); mine = os.path.join(f, 'ours'); os.mkdir(mine); groups = [os.path.join(mine, f'layer-{l}.groups') for l in layers]
        for l, g in zip(layers, groups): subprocess.run([fetch, 'make', os.path.join(f, 'plain.mkp'), str(l), g], check=True)
        from_ = groups[:]
        for l, some in small.items():  # as its maker leaves the notes: in any order, and where it went on a line is there twice. The sums are exact, so that the limit itself is met too
            to = os.path.join(mine, f'layer-{l}.groups'); g = os.path.join(f, f'layer-{l}'); os.rename(to, g + '.groups'); g += '.down3.'; subprocess.run([fetch, 'make', os.path.join(f, 'plain.mkp'), str(l), g + 'groups', 'small'], check=True); n = os.path.getsize(g + 'groups') // (320 + struct.unpack('<Q', open(g + 'groups', 'rb').read(40)[32:])[0])
            open(g + 'notes', 'w').write('0 9 9 9 1\n0 -9 9 1 1\n' + ''.join(f'{x} 0.25 0.125 {(0.25, 0.5)[x % 2] if some(x) else 0.75} {(0.5, 0.875)[x % 2]}\n' for x in reversed(range(n)))); pair = [g + 'groups', g.replace('.down3.', '.groups')]
            code, text = run(repack, '--merge', os.path.join(f, 'plain.mkp'), to, '--limit', '1', *pair); from_.remove(to); from_ += pair
            if code: raise RuntimeError(text)
        for l, (few, some) in today.items():  # few: as in `small`, or None if there is only one file. The model is then that of the merged files
            to = os.path.join(mine, f'layer-{l}.groups'); g = os.path.join(f, f'layer-{l}'); os.rename(to, g + '.groups'); pair = [g + '.groups', *([g + '.down3.groups'] if few else [])]; open(g + '.keep', 'w').write(f'{l} {some[-1]}\n')
            if few: subprocess.run([fetch, 'make', os.path.join(f, 'plain.mkp'), str(l), pair[1], 'small'], check=True)
            big, tiny_ = ({(e, p): (k, b) for e, p, k, b in heads(open(x, 'rb').read())} for x in (pair[0], pair[-1])); near = lambda x: x not in some[:-1]; each = 1 + max(e for e, _ in big)
            open(pair[-1][:-6] + 'notes', 'w').write(''.join(f'{x} 0.25 {0.125 if near(x) else 0.25} {0.125 if few(x) else 0.75} 0.5\n' if few else f'{x} 7 -1 3 {0.25 if near(x) else 0.5} 0.5\n' for x in range(each)))
            code, text = run(repack, '--merge', os.path.join(f, 'plain.mkp'), to, '--keep', g + '.keep', *pair); is_ = {(e, p): (k, b) for e, p, k, b in heads(open(to, 'rb').read())} if not code else {}
            check(list(is_) == list(big) and all(k != big[x][0] and b in plain if x[0] in some else (k, b) == (tiny_ if few and few(x[0]) and x[1] == 'ffn_down_exps' else big)[x] for x, (k, b) in is_.items()) and f'layer {l}:' in text and f' {len(some)} as today (' in text and f'; named to stay: {some[-1]})' in text, f'{arch}: layer {l} with {some} as today', text)
            [os.remove(x) for x in (*pair, pair[-1][:-6] + 'notes', g + '.keep')]
        [open(os.path.join(f, n), 'wb').write(original[n]) for n in left]; code, text = run(repack, os.path.join(f, 'plain.mkp'), os.path.join(f, 'direct.mkp'), '--limit', '1', *from_)
        if code: raise RuntimeError(text)
        if small: code, text = run(repack, os.path.join(f, 'plain.mkp'), os.path.join(f, 'merged.mkp'), *groups); check(not code and open(os.path.join(f, 'merged.mkp'), 'rb').read() == open(os.path.join(f, 'direct.mkp'), 'rb').read(), f'{arch}: merged files make the same model as the pairs', text); [os.remove(x) for x in (os.path.join(f, 'merged.mkp'), *(x for x in from_ if x not in groups))]; [os.remove(os.path.join(f, f'layer-{l}.down3.notes')) for l in small]
        direct = open(os.path.join(f, 'direct.mkp'), 'rb').read(); [os.remove(os.path.join(f, n)) for n in ('direct.mkp', *left)]
        code, text = run(sys.executable, os.path.join(here, '..', 'make', 'list.py'), mine, 'm-own', 'some/plain', 'c0ffee', *original)
        if code: raise RuntimeError(text)
        return original, {n: open(os.path.join(mine, n), 'rb').read() for n in os.listdir(mine)}, f, direct, left
    def offer(repo, original, beside, **k):  # the list names the repository
        l = json.loads(beside['list.json']); l['original']['repo'] = 'some/' + repo; ours[repo] = l['name']; r = repos[repo] = Repo({**original, **beside, 'list.json': json.dumps(l).encode()}, **k); return r
    def moody_own(r, name, a, e): x = rng.random(); return 503 if x < 0.05 and name != 'list.json' else r.files[name][a:a + (e - a) // 2] if x < 0.2 and name != 'list.json' else None
    third = lambda x: x % 3 == 1; every = lambda x: True; none = lambda x: False
    # Some experts stay as today, in the kinds of the original. What came out is looked at further down
    large(os.path.join(d, 'dense.gguf'), ['IQ3_XXS', 'IQ2_XS', 'IQ3_S']); dense = {'m.gguf': open(os.path.join(d, 'dense.gguf'), 'rb').read()}; made['dense'] = dense, truth(dense), []
    cases = []
    for arch, layers, today in (('qwen4exp', [0, 1, 2, 3], {1: (third, [0, 5, 6]), 2: (None, [3, 11]), 3: (None, [0, 7])}), ('glm5-next', [1, 2, 3, 4], {1: (none, [0, 1, 2]), 3: (third, [2, 6]), 4: (None, [7])}), ('dense', [0, 1, 2], {0: (third, [0, 5]), 1: (None, [2, 3]), 2: (lambda x: x < 3, [5, 1])})):
        original, beside, f, whole, left = own(arch, layers, today=today); l = json.loads(beside['list.json']); repo = f'today-{arch}'; shutil.rmtree(f); offer(repo, original, beside, mood=moody_own); cases.append((arch, today, beside, whole, left, l, repo, folder())); aside(f'{arch} with experts as today, as repack makes it', repo, cases[-1][-1], whole, 100000, left)

    # Whole layers
    for arch, layers in (('qwen4exp', None), ('glm5-next', None), ('large', [1]), ('large', [0, 2]), ('large', [0, 1, 2])):
        if arch == 'large': made[arch] = files, want, []
        else: layers = [int(re.search(r'blk\.(\d+)\.ffn_down_exps', t.name)[1]) for t in gguf.GGUFReader(os.path.join(d, arch + '.gguf')).tensors if 'ffn_down_exps.weight' in t.name][::2]
        original, beside, f, whole, left = own(arch, layers); repo = f'own-{arch}-{len(layers)}'; r = offer(repo, original, beside); piece = 100000; code, text = end(start(repo, f, piece)); model = os.path.join(f, 'm-own.mkp')
        got = open(model, 'rb').read() if not code else b''; l = json.loads(beside['list.json']); loads = sum(x.get('rest', x)['size'] for x in l['original']['files']) + sum(x['size'] for x in l['layers']); skipped = sum(map(len, original.values())) + sum(x['size'] for x in l['layers']) - loads
        check(got == whole and skipped > 0 and f'before 0 of {loads}\n' in text and f'loaded {loads}\n' in text and sorted(os.listdir(f)) == sorted(['plain.mkp', 'ours', 'm-own.mkp', *left]) and r.sent < loads + (len(layers) + 2) * (1 << 20) + (3 << 19), f'{arch} with our own experts in layers {layers}, as repack makes it', f'{text}\n{len(got)} bytes, {len(whole)} expected, {r.sent} sent, {loads} needed, {skipped} left out; {os.listdir(f)}')
    offer('own-moody', original, beside, mood=moody_own); aside('our own experts and connections that break', 'own-moody', folder(), whole, 200000, also=lambda t: 'waiting' in t)
    r = offer('own-slow', original, beside, slow=3); f = folder(); model = os.path.join(f, 'm-own.mkp'); kills = 0
    while kills < 12 and not os.path.exists(model): until('own-slow', f, 60000, r.sent + (0 if os.path.exists(model + '.part') else 5 << 20) + rng.randrange(loads // 8)); kills += 1
    r.slow = 0; right(f'our own experts and {kills} kills', 'own-slow', f, whole, 60000, also=lambda t: r.sent < loads * 1.1 + kills * 6 * 60000 + (7 << 20))
    r = offer('own-late', original, beside, slow=2); f = folder(); groups_from = sum(map(len, original.values())) - skipped + (2 << 20); until('own-late', f, 60000, groups_from + loads // 5); r.slow = 0; was = r.sent; right('a stop among our own experts', 'own-late', f, whole, 60000, also=lambda t: r.sent - was < loads // 2 and 'before 0 ' not in t)
    layer = 'layer-1.groups'; end_ = len(beside[layer]) // 2
    def flip(b, at): b = bytearray(b); b[at] ^= 1; return bytes(b)
    def wrong_own(times):
        seen = [0]
        def mood(r, name, a, e):
            if name == layer and a <= end_ < e and seen[0] < times: seen[0] += 1; return flip(r.files[name][a:e], end_ - a)
        return mood
    offer('own-once', original, beside, mood=wrong_own(1)); right('a damaged file of ours is loaded again', 'own-once', folder(), whole, 60000, also=lambda t: 'broken' in t)
    offer('own-always', original, beside, mood=wrong_own(99)); f = folder(); code, text = end(start('own-always', f, 60000)); check(code == 1 and '2回とも違って' in text and layer in text and not os.path.exists(os.path.join(f, 'm-own.mkp')), 'one that stays damaged is not used, and named', text)
    r = offer('own-always', original, beside); right('and the rest is kept', 'own-always', f, whole, 60000, also=lambda t: r.sent < loads)
    def refused_own(what, says, repo, most=6 << 20): f = folder(); r = repos[repo]; code, text = end(start(repo, f, 60000)); check(code == 1 and says in text and r.sent < most and not any(x.endswith('.mkp') for x in os.listdir(f)), what, f'{text}\n{r.sent} sent; {os.listdir(f)}')
    offer('own-gone', original, {n: b for n, b in beside.items() if n != layer}); refused_own('a layer that is not there', '404', 'own-gone')
    l = json.loads(beside['list.json']); swapped = {**l, 'layers': [{**x, 'name': l['layers'][(i + 1) % 3]['name'], 'size': l['layers'][(i + 1) % 3]['size'], 'sha256': l['layers'][(i + 1) % 3]['sha256']} for i, x in enumerate(l['layers'])]}
    offer('own-swapped', original, {**beside, 'list.json': json.dumps(swapped).encode()}); refused_own('experts of another layer', '元のモデルに合いません', 'own-swapped')
    offer('own-version', {n: flip(b, len(b) - 9) for n, b in original.items()}, beside, sums=False); refused_own('another version of the original', '版と違う', 'own-version')
    lost = json.loads(beside['list.json']); lost['original']['files'][[i for i, x in enumerate(lost['original']['files']) if 'rest' in x][0]].pop('rest'); offer('own-rest', original, {**beside, 'list.json': json.dumps(lost).encode()}); refused_own('a list that cannot check the original', '一覧が、元のモデルに合いません', 'own-rest')
    old = {**l}; del old['format']; offer('own-old', original, {**beside, 'list.json': json.dumps(old).encode()}); check(l['format'] == 'MKPACK01' and not any('ways' in x for x in l['layers']), 'a list without mixed layers has nothing new but the format'); right('a list from before the formats', 'own-old', folder(), whole, 200000)
    for what, new in (('a list for a later program', {**l, 'format': 'MKPACK03'}), ('one that has another form as well', {'format': 'MKPACK03', 'parts': []})): ours['own-new'] = 'm-own'; r = repos['own-new'] = Repo({**original, **beside, 'list.json': json.dumps(new).encode()}); refused_own(what, 'modelkaizoの新しい版が必要です', 'own-new', len(json.dumps(new)) + 1); check(len(r.asked) == 1, f'{what}: nothing else is asked for', r.asked)
    for what, change in (('no list', b'<html>'), ('a list with a path', json.dumps({**l, 'layers': [{**l['layers'][0], 'name': '../layer-0.groups'}]}).encode()), ('a list with the name of the original', json.dumps({**l, 'name': 'm'}).encode()), ('a list with a layer twice', json.dumps({**l, 'layers': l['layers'][:1] * 2}).encode())):
        ours['own-list'] = 'm-own'; repos['own-list'] = Repo({'list.json': change}); refused_own(what, '一覧の内容が正しくありません', 'own-list')
    offer('own-whole', original, beside, ranges=False); refused_own('our own experts from a server without ranges', '一部だけ', 'own-whole', 1 << 40)

    # Layers of which some experts have the smaller `down`
    for arch, layers, small, forms in (('qwen4exp', None, (third, every, none), 'MKPACK02'), ('glm5-next', None, (lambda x: x % 3 != 1, third, every), 'MKPACK02'), ('large', [0, 1, 2], (none, every, None), 'MKPACK01'), ('large', [0, 1, 2], (third, None, lambda x: x < 4), 'MKPACK02')):
        layers = layers or [int(re.search(r'blk\.(\d+)\.', t.name)[1]) for t in gguf.GGUFReader(os.path.join(d, arch + '.gguf')).tensors if 'ffn_down_exps.weight' in t.name]
        original, beside, f, whole, left = own(arch, layers, {l: small[i % 3] for i, l in enumerate(layers) if small[i % 3]}); l = json.loads(beside['list.json']); repo = f'mixed-{arch}-{forms}'; r = offer(repo, original, beside); code, text = end(start(repo, f, 100000)); model = os.path.join(f, 'm-own.mkp'); got = open(model, 'rb').read() if not code else b''
        mine = {x['name']: x for x in l['layers']}; loads = sum(x.get('rest', x)['size'] for x in l['original']['files'] + l['layers']); asked = {n: [e - a for m, a, e in r.asked if m == n and e - a > 320] for n in mine}  # without the looks at the heads
        check(got == whole and l['format'] == forms == got[:8].decode() and f'loaded {loads}\n' in text, f'{arch} with mixed layers, as repack makes it', f'{text}\n{len(got)} bytes, {len(whole)} expected; {l}')
        check(all(sum(asked[n]) == x['size'] and len(asked[n]) < x['size'] / 40000 + 3 for n, x in mine.items()), f'{arch}: each file in one go', f'{asked} {mine}'); shutil.rmtree(f)
    check([x.get('ways') for x in l['layers']] == [[0, 1, 0, 0, 1, 0], None, [0, 0, 0, 0, 1, 1]], 'what the list says of them', l['layers'])
    f = folder(); open(os.path.join(f, 'layer-1.down3.groups'), 'wb').close(); code, text = run(sys.executable, os.path.join(here, '..', 'make', 'list.py'), f, 'm-own', 'some/plain', 'c0ffee', *original); check(code == 1 and 'repack --merge' in text and os.listdir(f) == ['layer-1.down3.groups'], 'no list of files that are not merged', text)
    offer('mix-moody', original, beside, mood=moody_own); aside('mixed layers and connections that break', 'mix-moody', folder(), whole, 200000, also=lambda t: 'waiting' in t)
    r = offer('mix-slow', original, beside, slow=3); f = folder(); model = os.path.join(f, 'm-own.mkp'); kills = 0
    while kills < 12 and not os.path.exists(model): until('mix-slow', f, 60000, r.sent + (0 if os.path.exists(model + '.part') else 4 << 20) + rng.randrange(loads // 8)); kills += 1
    r.slow = 0; right(f'mixed layers and {kills} kills', 'mix-slow', f, whole, 60000, also=lambda t: r.sent < loads * 1.1 + kills * 6 * 60000 + (7 << 20))
    third_ = 'layer-2.groups'; size_ = len(beside[third_]); r = offer('mix-late', original, beside, slow=2); f = folder(); p = start('mix-late', f, 60000)
    while p.poll() is None and not any(n == third_ and a > size_ // 2 and e - a > 320 for n, a, e in r.asked): time.sleep(0.002)
    p.kill(); end(p); r.slow = 0; r.asked.clear(); right('a stop within a mixed layer', 'mix-late', f, whole, 60000, also=lambda t: r.asked and {n for n, a, e in r.asked} <= {'list.json', third_} and sum(e - a for n, a, e in r.asked if n == third_) < size_)
    def damaged(times):  # among the weights of the last expert, which has the smaller one
        seen = [0]
        def mood(r, n, a, e):
            if n == third_ and a <= size_ - 5000 < e and seen[0] < times: seen[0] += 1; return flip(r.files[n][a:e], size_ - 5000 - a)
        return mood
    offer('mix-once', original, beside, mood=damaged(1)); right('a damaged record of the smaller ones is loaded again', 'mix-once', folder(), whole, 60000, also=lambda t: 'broken' in t)
    offer('mix-always', original, beside, mood=damaged(99)); refused_own('one that stays damaged', '2回とも違って', 'mix-always', 1 << 40)
    def but(**k): return [*l['layers'][:2], {**l['layers'][2], **k}]
    fits_not, wrong_list = '元のモデルに合いません', '一覧の内容が正しくありません'
    for what, says, x in (('too few experts', fits_not, but(ways=[0, 0, 0, 0, 1])), ('too many', fits_not, but(ways=[0, 0, 0, 0, 1, 1, 1])), ('other ways than those of the file', fits_not, but(ways=[0, 1, 0, 0, 1, 1])), ('a mixed layer that is not called one', fits_not, but(ways=[])), ('ways in another order', wrong_list, but(ways=[1, 0, 0, 0, 1, 1])), ('a way that is left out', wrong_list, but(ways=[0, 0, 0, 0, 2, 2])), ('half a way', wrong_list, but(ways=[0, 0, 0, 0, 0.5, 1])), ('ways that are no numbers', wrong_list, but(ways=['0'] * 6)), ('a mixed layer twice', wrong_list, l['layers'] + l['layers'][2:])):
        offer('mix-wrong', original, {**beside, 'list.json': json.dumps({**l, 'layers': x}).encode()}); refused_own(what, says, 'mix-wrong')

    for w in waits: w.result()
    for arch, today, beside, whole, left, l, repo, f in cases:
        got = open(os.path.join(f, 'm-own.mkp'), 'rb').read() if os.path.exists(os.path.join(f, 'm-own.mkp')) else b''; ways = {x['layer']: x.get('ways') for x in l['layers']}
        check(l['format'] == 'MKPACK02' == got[:8].decode() and all(ways[i] and all(b in got for e, p, k, b in heads(beside[f'layer-{i}.groups']) if e in some) for i, (few, some) in today.items()), f'{arch}: with the bytes of today', ways); shutil.rmtree(f)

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
