# Writes FOLDER/list.json for a model made of an original on the hub and of our own experts in FOLDER (layer-N.groups, see run.sh):
#   python3 -I list.py FOLDER NAME REPO COMMIT PATH...
# NAME: what the model is called. PATH: the original's GGUF files, all of them, in their order. Once FOLDER is on a web server, the address of its list.json
# is what `start` takes for the address of a model. Layers without a file stay as in the original.
# Files that lose experts are read once from the hub, without keeping them: `rest` is the SHA-256 of what is left, by which a download without those experts is checked.
import hashlib, json, os, re, struct, subprocess, sys, urllib.parse
folder, name, repo, commit, *paths = sys.argv[1:]; hub = os.environ.get('HF_ENDPOINT') or 'https://huggingface.co'; piece = 1 << 24
def curl(path): return subprocess.Popen(['curl', '--disable', '-fsSL', hub + path], stdout=subprocess.PIPE)
def places(b):  # of the tensors in a file that begins with b, in their order: where each begins, and its name
    at = 8
    def num(f): nonlocal at; v, = struct.unpack_from('<' + f, b, at); at += struct.calcsize(f); return v
    def text(): nonlocal at; n = num('Q'); at += n; return b[at - n:at].decode('utf8', 'replace')
    def value(t):
        if t == 8: return text()
        if t == 9: k, n = num('I'), num('Q'); return [value(k) for _ in range(n)]
        return num('BbHhIif?__Qqd'[t])
    count, keys = num('Q'), num('Q'); kv = {}; r = []
    for _ in range(keys): k = text(); kv[k] = value(num('I'))
    for _ in range(count): n = text(); [num('Q') for _ in range(num('I'))]; num('I'); r.append((num('Q'), n))
    at += -at % kv.get('general.alignment', 32); return sorted((at + o, n) for o, n in r)

p = curl(f'/api/models/{urllib.parse.quote(repo)}/revision/{commit}?blobs=true'); page = json.load(p.stdout); known = {x['rfilename']: x for x in page['siblings']}
layers, ours = [], set()
for f in os.listdir(folder):
    if m := re.fullmatch(r'layer-(\d+)\.groups', f):
        with open(os.path.join(folder, f), 'rb') as x:
            while len(h := x.read(320)) == 320 and h.startswith(b'MKGROUP1') and struct.unpack_from('<i', h, 24)[0] == 0: ours.add(h[240:].rstrip(b'\0').decode()); x.seek(struct.unpack_from('<Q', h, 32)[0], 1)  # what expert 0 has, all have
            x.seek(0); layers.append({'layer': int(m[1]), 'name': f, 'size': os.path.getsize(x.name), 'sha256': hashlib.file_digest(x, 'sha256').hexdigest()})
if not layers: sys.exit(f'no layer-N.groups in {folder}')
layers.sort(key=lambda x: x['layer']); left_out = {n + '.weight' for n in ours} | {n.replace('gate', 'gate_up') + '.weight' for n in ours if 'gate' in n and n.replace('gate', 'up') in ours}; files = []
for path in paths:
    size, sha = known[path]['size'], known[path]['lfs']['sha256']; files.append({'path': path, 'size': size, 'sha256': sha}); p = curl(f'/{urllib.parse.quote(repo)}/resolve/{commit}/{urllib.parse.quote(path)}'); b = p.stdout.read(min(size, 1 << 26))
    t = places(b); gaps = [(a, e) for (a, n), (e, _) in zip(t, t[1:] + [(size, '')]) if n in left_out]
    if not gaps: p.kill(); continue
    all_, rest, at = hashlib.sha256(), hashlib.sha256(), 0
    while b:
        all_.update(b); a = 0
        for x, y in gaps:
            if x < at + len(b) and y > at: rest.update(b[a:max(a, x - at)]); a = min(len(b), y - at)
        rest.update(b[a:]); at += len(b); b = p.stdout.read(piece)
    if at != size or all_.hexdigest() != sha: sys.exit(f'{path} did not arrive whole: try again')
    files[-1]['rest'] = {'size': size - sum(e - a for a, e in gaps), 'sha256': rest.hexdigest()}
with open(os.path.join(folder, 'list.json'), 'w', encoding='utf8') as f: json.dump({'name': name, 'original': {'repo': repo, 'commit': commit, 'licence': (page.get('cardData') or {}).get('license', ''), 'files': files}, 'layers': layers}, f, indent=1)
print(f"{len(layers)} layers, {sum(x['size'] for x in layers) / 1e9:.2f} GB of our own and {sum(f.get('rest', f)['size'] for f in files) / 1e9:.2f} GB of the original")
