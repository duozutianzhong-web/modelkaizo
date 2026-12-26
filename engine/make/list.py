# Writes FOLDER/list.json for a model made of an original on the hub and of our own experts in FOLDER (layer-N.groups, see run.sh):
#   python3 -I list.py FOLDER NAME REPO COMMIT PATH...
# NAME: what the model is called. PATH: the original's GGUF files, all of them, in their order. Once FOLDER is on a web server, the address of its list.json
# is what `start` takes for the address of a model. Layers without a file stay as in the original.
# With layer-N.down3.groups and its .notes beside layer-N.groups the experts of a layer are mixed as `repack --limit LIMIT` does it, 1 if not given:
#   REPACK=build/repack LIMIT=1 python3 -I list.py ...
# where that program chooses. `experts` of a second file for a layer are those that take its `down`, and only the records that somebody takes are loaded.
# `format` is the kind of model file that comes of it. A program that does not know it asks for a newer one; those from before the mixed layers refuse a second file.
# Files that lose experts are read once from the hub, without keeping them: `rest` is the SHA-256 of what is left, by which a download without those experts is checked.
import hashlib, itertools, json, os, re, struct, subprocess, sys, urllib.parse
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

def sums(blocks, gaps):  # -> size, SHA-256, and both of what is left without the gaps
    all_, rest, at = hashlib.sha256(), hashlib.sha256(), 0
    for b in blocks:
        all_.update(b); a = 0
        for x, y in gaps:
            if x < at + len(b) and y > at: rest.update(b[a:max(a, x - at)]); a = min(len(b), y - at)
        rest.update(b[a:]); at += len(b)
    return at, all_.hexdigest(), {'size': at - sum(y - x for x, y in gaps), 'sha256': rest.hexdigest()}
def records(f):  # of a file with experts, see ../src/groups.h: where each begins and ends, whose it is, its name, and how it is stored
    at, r = 0, []
    with open(os.path.join(folder, f), 'rb') as x:
        while len(h := x.read(320)) == 320 and h.startswith(b'MKGROUP1'): e, n = struct.unpack_from('<i', h, 24)[0], struct.unpack_from('<Q', h, 32)[0]; r.append((at, at + 320 + n, e, h[240:].rstrip(b'\0').decode(), h[8:24] + h[28:40] + h[48:240])); at += 320 + n; x.seek(at)
    n = sum(x[2] == 0 for x in r)
    if not n or at != os.path.getsize(x.name) or len(r) % n or any((e, *what) != (i // n, *r[i % n][3:]) for i, (_, _, e, *what) in enumerate(r)): sys.exit(f'{f}: it must have the same parts in the same kinds for every expert, in the order of their numbers')
    return r, n

p = curl(f'/api/models/{urllib.parse.quote(repo)}/revision/{commit}?blobs=true'); page = json.load(p.stdout); known = {x['rfilename']: x for x in page['siblings']}
layers, ours, mixed = [], set(), False
for f in os.listdir(folder):
    if (m := re.fullmatch(r'(layer-\d+)\.down3\.groups', f)) and not os.path.exists(os.path.join(folder, m[1] + '.groups')): sys.exit(f'{f} lies there without {m[1]}.groups')
    if m := re.fullmatch(r'layer-(\d+)\.groups', f):
        big, n = records(f); ours |= {x[3] for x in big[:n]}; files = [(f, big)]; some = set(); down = f'blk.{m[1]}.ffn_down_exps'
        if os.path.exists(os.path.join(folder, second := f'layer-{m[1]}.down3.groups')):
            small, one = records(second); count = len(big) // n; files.append((second, small)); was = [x[4] for x in big[:n] if x[3] == down]
            if one > 1 or small[0][3] != down or len(small) != count or not was: sys.exit(f'{second} must have the `down` of the experts in {f}, and nothing else')
            some = {int(x) for x in subprocess.run([os.environ.get('REPACK') or 'repack', '--small', str(count), os.path.join(folder, second[:-6] + 'notes'), '--limit', os.environ.get('LIMIT') or '1'], check=True, stdout=subprocess.PIPE, encoding='utf8').stdout.split()}
            if 0 < len(some) < count and was[0] != small[0][4]:
                if was[0][:4] == small[0][4][:4]: sys.exit(f'{second} is of the same kind as {f}, but with another table')
                mixed = True
        first = True
        for g, all_ in files:
            left = [(a, e) for a, e, x, part, _ in all_ if (part == down and x in some) != (g != f)]
            if len(left) == len(all_): continue  # nobody takes anything from it
            with open(os.path.join(folder, g), 'rb') as x: *all_, rest = sums(iter(lambda: x.read(piece), b''), left)
            layers.append({'layer': int(m[1]), 'name': g, 'size': all_[0], 'sha256': all_[1], **({'rest': rest} if left else {}), **({} if first else {'experts': sorted(some)})}); first = False
if not layers: sys.exit(f'no layer-N.groups in {folder}')
layers.sort(key=lambda x: x['layer']); left_out = {n + '.weight' for n in ours} | {n.replace('gate', 'gate_up') + '.weight' for n in ours if 'gate' in n and n.replace('gate', 'up') in ours}; files = []
for path in paths:
    size, sha = known[path]['size'], known[path]['lfs']['sha256']; files.append({'path': path, 'size': size, 'sha256': sha}); p = curl(f'/{urllib.parse.quote(repo)}/resolve/{commit}/{urllib.parse.quote(path)}'); b = p.stdout.read(min(size, 1 << 26))
    t = places(b); gaps = [(a, e) for (a, n), (e, _) in zip(t, t[1:] + [(size, '')]) if n in left_out]
    if not gaps: p.kill(); continue
    at, all_, rest = sums(itertools.chain([b], iter(lambda: p.stdout.read(piece), b'')), gaps)
    if at != size or all_ != sha: sys.exit(f'{path} did not arrive whole: try again')
    files[-1]['rest'] = rest
with open(os.path.join(folder, 'list.json'), 'w', encoding='utf8') as f: json.dump({'format': 'MKPACK02' if mixed else 'MKPACK01', 'name': name, 'original': {'repo': repo, 'commit': commit, 'licence': (page.get('cardData') or {}).get('license', ''), 'files': files}, 'layers': layers}, f, indent=1)
print(f"{len({x['layer'] for x in layers})} layers, {sum(x.get('rest', x)['size'] for x in layers) / 1e9:.2f} GB of our own and {sum(f.get('rest', f)['size'] for f in files) / 1e9:.2f} GB of the original")
