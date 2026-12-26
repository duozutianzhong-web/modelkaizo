# fuzz.py N SECONDS FAMILY...: random texts, reference against engine
import sys, os, re, pickle, json, lzma, time, struct, subprocess, threading, collections
T = '/tmp/claude-0/s/353313142956/scratchpad/tokenizers'; sys.path[:0] = [T + '/src', T + '/py']
import numpy as np, mkp
from cases import cases
os.environ['RAYON_NUM_THREADS'] = '2'; os.environ['TOKENIZERS_PARALLELISM'] = 'true'
from tokenizers import Tokenizer
BIN = os.environ.get('TK', T + '/tk')
NEMO = None
def unpack(name):
    p = f'/dev/shm/mktok-{os.getpid()}-{name}.mkp'; open(p, 'wb').write(lzma.open(f'{T}/dat/{name}.mkp.xz').read()); return p
def hf(name, d, regex_of=None):
    j = json.load(lzma.open(f'{T}/dat/{name}.json.xz')); role = d['types']
    for a in j['added_tokens']: a['special'] = a['id'] >= len(role) or role[a['id']] != 4  # the converter's opinion of what is a control token counts
    if regex_of: j['pre_tokenizer'] = json.load(lzma.open(f'{T}/dat/{regex_of}.json.xz'))['pre_tokenizer']
    t = Tokenizer.from_str(json.dumps(j)); t.encode_special_tokens = True
    return lambda texts: [e.ids for e in t.encode_batch_fast(texts, add_special_tokens=False)]
def spm(name):
    import sentencepiece; s = sentencepiece.SentencePieceProcessor(model_file=f'{T}/dat/{name}.spm'); return lambda texts: s.encode(texts, num_threads=2)
def tiktok(path, pat):
    import tiktoken; from tiktoken.load import load_tiktoken_bpe
    e = tiktoken.Encoding('x', pat_str=pat, mergeable_ranks=load_tiktoken_bpe(path), special_tokens={}); return lambda texts: e.encode_ordinary_batch(texts, num_threads=2)
QWEN4 = r"(?i:'s|'t|'re|'ve|'m|'ll|'d)|[^\r\n\p{L}\p{N}]?[\p{L}\p{M}]+|\p{N}| ?[^\s\p{L}\p{M}\p{N}]+[\r\n]*|\s*[\r\n]+|\s+(?!\S)|\s+"
class Engine:
    def __init__(s, path): s.p = subprocess.Popen([BIN, 'serve', path], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
    def __call__(s, texts):
        b = struct.pack('<I', len(texts)) + b''.join(struct.pack('<I', len(t)) + t for t in texts); th = threading.Thread(target=lambda: (s.p.stdin.write(b), s.p.stdin.flush())); th.start()
        n, = struct.unpack('<I', s.p.stdout.read(4)); a = np.frombuffer(s.p.stdout.read(4 * n), '<i4').tolist(); th.join(); r = []; i = 0
        for _ in texts: k = a[i]; r.append(a[i+1:i+1+k]); i += k + 1
        return r
def open_family(name):
    ref, _, kind = name.partition(':')
    if ref == 'qwen4': path = '/home/user/models/qwen4/model.mkp'; return Engine(path), tiktok(T + '/../tokref/tiktoken.model', QWEN4), mkp.read(path)
    path = unpack(ref); d = mkp.read(path); e = Engine(path)
    if ref in ('mistral32', 'ministral3'): kind = kind or 'nemo'
    return e, spm(ref) if kind == 'spm' else hf(ref, d, kind or None), d
MADE = {}; N_MAX = int(sys.argv[1])
def made(seed):  # the same texts serve every family of a run
    if seed not in MADE:
        p = f'/dev/shm/mktok-cases/{seed}'
        if os.path.exists(p): c = pickle.load(open(p, 'rb'))
        else:
            c = cases(seed, 10000)
            if N_MAX >= 1000000: os.makedirs('/dev/shm/mktok-cases', exist_ok=True); pickle.dump(c, open(f'{p}.{os.getpid()}', 'wb')); os.replace(f'{p}.{os.getpid()}', p)
        MADE[seed] = c, [x.decode('utf-8', 'replace') for x in c]
    return MADE[seed]
def main():
    N, limit = int(sys.argv[1]), float(sys.argv[2]); seed0 = int(os.environ.get('SEED', '1'))
    for name in sys.argv[3:]:
        t0 = time.time(); eng, ref, d = open_family(name); done = bad = 0; shown = []; tr = te = 0; tok = d['tokens']; control = re.compile(b'|'.join(re.escape(t) for t, k in zip(tok, d['types']) if k == 3 and t) or b'(?!)') if name.endswith(':spm') else None
        for b in range(0, N, 10000):
            if time.time() - t0 > limit: break
            c, text = made(seed0 * 1000003 + b)
            t = time.time(); want = ref(text); tr += time.time() - t; t = time.time(); got = eng(c); te += time.time() - t; done += len(c)
            for x, w, g in zip(c, want, got):
                if list(w) != g and not (control and control.search(x)): bad += 1; shown.append(x) if len(shown) < 400 else None
        print(f'== {name}: {done} texts, {bad} differ; reference {tr:.0f} s, engine {te:.1f} s, all {time.time()-t0:.0f} s', flush=True)
        same = lambda x: (control and control.search(x)) or list(ref([x.decode('utf-8', 'replace')])[0]) == eng([x])[0]
        kinds = {}
        for x in shown[:int(os.environ.get('SHRINK', '60'))]:  # shortest text that still differs
            u = list(x.decode('utf-8', 'replace')); again = True
            while again:
                again = False
                for k in (8, 4, 2, 1):
                    i = 0
                    while i + k <= len(u):
                        v = u[:i] + u[i+k:]
                        if v and not same(''.join(v).encode()): u = v; again = True
                        else: i += 1
            s = ''.join(u) if not same(''.join(u).encode()) else x; kinds.setdefault(s, 0); kinds[s] += 1
        for s, n in sorted(kinds.items(), key=lambda z: (-z[1], len(z[0])))[:int(os.environ.get('SHOW', '14'))]:
            b = s.encode() if isinstance(s, str) else s; w = ref([b.decode('utf-8', 'replace')])[0]; g = eng([b])[0]; name_of = lambda i: tok[i].decode('utf-8', 'replace') if 0 <= i < len(tok) else '?'
            print(f'  {n}x {ascii(s)} want {list(w)[:14]} {[ascii(name_of(i))[1:-1] for i in w][:10]} got {g[:14]} {[ascii(name_of(i))[1:-1] for i in g][:10]}', flush=True)
        eng.p.stdin.close(); eng.p.wait(); p = f'/dev/shm/mktok-{os.getpid()}-{name.partition(":")[0]}.mkp'; os.path.exists(p) and os.remove(p)
main()
