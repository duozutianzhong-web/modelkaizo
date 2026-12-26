import sys, subprocess, struct, random; T = sys.argv[1]; sys.path.insert(0, T + '/src')
from cases import cases
r = random.Random(5); bad = n = 0
for k in range(int(sys.argv[2])):
    c = cases(k + 99, 20000); c += [bytes(r.choice((r.randrange(256), r.randrange(0x80, 0xc0), r.choice(b'\xe0\xed\xf0\xf4\xe3\xf4\xc2\xc1a'))) for _ in range(r.randrange(1, 12))) for _ in range(100000)]
    o = subprocess.run([T + '/stream'], input=b''.join(struct.pack('<I', len(x)) + x for x in c), stdout=subprocess.PIPE).stdout; i = 0
    for x in c:
        l, = struct.unpack_from('<I', o, i); y = o[i+4:i+4+l]; i += 4 + l; n += 1
        if y != x.decode('utf-8', 'replace').encode(): bad += 1; bad < 9 and print(x, y)
print(n, 'texts,', bad, 'differ')
