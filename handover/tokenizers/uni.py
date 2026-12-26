import sys; sys.path.insert(0, sys.argv[1])
import unicodedata as U, collections
from tokenizers import pre_tokenizers as P, normalizers as N, Regex
import tiktoken, regex
cat16 = {}
for l in open(sys.argv[2]):
    l = l.split('#')[0].strip()
    if not l: continue
    a, c = [x.strip() for x in l.split(';')[:2]]; r = [int(x, 16) for x in a.split('..')]
    for x in range(r[0], r[-1]+1): cat16[x] = c
cps = [c for c in range(0x110000) if not 0xD800 <= c < 0xE000]
def ver(c): 
    return cat16.get(c, 'Cn')
def onig(pat):
    p = P.Split(Regex(pat), 'isolated'); s = 'a' if False else None; hit = set()
    # one code point per call, in blocks separated by a sentinel
    for i in range(0, len(cps), 1000):
        b = cps[i:i+1000]; t = ''.join(chr(c) for c in b)
        q = P.Split(Regex(pat), 'removed'); kept = ''.join(x for x, _ in q.pre_tokenize_str(t)); hit |= set(b) - set(map(ord, kept))
    return hit
def show(name, got, want):
    d = sorted(got ^ want); print(name, 'differs from Unicode 16 at', len(d), [f'{x:x}:{cat16.get(x,"Cn")}' for x in d[:12]], '...', [f'{x:x}' for x in d[-3:]])
nf = N.NFC(); d = [c for c in cps if nf.normalize_str(chr(c)) != U.normalize('NFC', chr(c))]; print('NFC singles differ from', U.unidata_version, len(d), [hex(x) for x in d[:20]])
marks = [c for c in cps if U.combining(c and chr(c) or 'a')]
import random; random.seed(1)
bad = collections.Counter()
for c in marks:
    for a in 'ae\u0301\u3099\u0327':
        s = a + chr(c) + '\u0323'
        if nf.normalize_str(s) != U.normalize('NFC', s): bad[c] += 1
print('NFC marks differ', len(bad), [hex(x) for x in sorted(bad)][:400], max(set(marks)-set(bad)))
for n, f in (('L', lambda c: c[0] == 'L'), ('M', lambda c: c[0] == 'M'), ('N', lambda c: c[0] == 'N'), ('P', lambda c: c[0] == 'P'), ('S', lambda c: c[0] == 'S'), ('Lu', lambda c: c == 'Lu'), ('Ll', lambda c: c == 'Ll'), ('Lm', lambda c: c == 'Lm'), ('Lt', lambda c: c == 'Lt'), ('Lo', lambda c: c == 'Lo')):
    want = {c for c in cps if f(cat16.get(c, 'Cn'))}; show('onig ' + n, onig(r'\p{%s}' % n), want)
print('onig \\s', [hex(x) for x in sorted(onig(r'\s'))]); print('onig \\d', len(onig(r'\d')))
print('digits', len({c for c in cps if len(P.Digits(True).pre_tokenize_str('a'+chr(c))) == 2} ^ {c for c in cps if cat16.get(c,'Cn')[0] == 'N'}))
def rust(pat):
    e = tiktoken.Encoding('x', pat_str=pat, mergeable_ranks={bytes([i]): i for i in range(256)}, special_tokens={}); hit = set()
    for i in range(0, len(cps), 1000):
        b = cps[i:i+1000]; hit |= set(map(ord, e.decode(e.encode_ordinary(''.join(map(chr, b))))))
    return hit
for n in 'LMNPS': show('tiktoken ' + n, rust(r'\p{%s}' % n), {c for c in cps if cat16.get(c, 'Cn')[0] == n})
print('tiktoken \\s', [hex(x) for x in sorted(rust(r'\s'))])
