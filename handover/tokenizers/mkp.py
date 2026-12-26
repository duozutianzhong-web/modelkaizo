# Reads and writes the directory of a .mkp file (tokenizer part only).
import struct
class R:
    def __init__(s, b): s.b, s.p = b, 0
    def u64(s): v = struct.unpack_from('<Q', s.b, s.p)[0]; s.p += 8; return v
    def st(s): n = s.u64(); v = s.b[s.p:s.p+n]; s.p += n; return v
def read(path):
    f = open(path, 'rb'); h = f.read(24); off, ln = struct.unpack('<QQ', h[8:]); f.seek(off); r = R(f.read(ln)); d = {}
    ints = {}
    for _ in range(r.u64()):
        k = r.st().decode(); n = r.u64(); ints[k] = list(struct.unpack_from(f'<{n}q', r.b, r.p)); r.p += 8*n
    reals = {}
    for _ in range(r.u64()): k = r.st().decode(); reals[k] = struct.unpack_from('<d', r.b, r.p)[0]; r.p += 8
    tokens = [r.st() for _ in range(r.u64())]; merges = [r.st() for _ in range(r.u64())]
    n = r.u64(); types = list(struct.unpack_from(f'<{n}q', r.b, r.p)); r.p += 8*n
    # sizes of the plain structs
    PM, PV, PE, PR = 40, 16, 8+3*40, 32
    for _ in range(r.u64()): r.st(); r.p += PM
    for _ in range(r.u64()): r.st(); r.p += PV
    n = r.u64(); r.p += PE*n; r.p += 8 + 2*PR; r.st()
    texts = {}; scores = []
    if r.p < len(r.b):
        for _ in range(r.u64()): k = r.st().decode(); texts[k] = r.st().decode('utf-8', 'replace')
        n = r.u64(); scores = list(struct.unpack_from(f'<{n}f', r.b, r.p)); r.p += 4*n
    assert r.p == len(r.b), (r.p, len(r.b))
    return dict(ints=ints, reals=reals, tokens=tokens, merges=merges, types=types, texts=texts, scores=scores)
def write(path, d):
    u = lambda n: struct.pack('<Q', n); s = lambda b: u(len(b)) + (b if isinstance(b, bytes) else b.encode())
    st = lambda x: x if isinstance(x, bytes) else x.encode()
    o = [u(len(d['ints']))]
    for k, v in sorted(d['ints'].items()): o += [s(st(k)), u(len(v)), struct.pack(f'<{len(v)}q', *v)]
    o.append(u(0))
    for l in (d['tokens'], d['merges']): o.append(u(len(l))); o += [s(st(x)) for x in l]
    o += [u(len(d['types'])), struct.pack(f"<{len(d['types'])}q", *d['types'])]
    o += [u(0), u(0), u(0), bytes(8+64), s(b'')]
    o.append(u(len(d['texts'])))
    for k, v in sorted(d['texts'].items()): o += [s(st(k)), s(st(v))]
    o += [u(len(d['scores'])), struct.pack(f"<{len(d['scores'])}f", *d['scores'])]
    b = b''.join(o); open(path, 'wb').write(b'MKPACK01' + struct.pack('<QQ', 24, len(b)) + b)
