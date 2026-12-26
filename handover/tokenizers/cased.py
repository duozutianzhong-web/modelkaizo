import json, lzma, sys, regex
cat = {}
exec(open(sys.argv[2]).read().split("def rows")[0].replace("import re, sys", "").replace("D = sys.argv[1]", "D = sys.argv[3]").split("def table")[0])
j = json.load(lzma.open(sys.argv[1])); p = j['pre_tokenizer']['pretokenizers']
s = {ord(c) for c in regex.findall(p[1]['pattern']['Regex'].replace('\\s?', '').rstrip('+'), ''.join(map(chr, [c for c in range(0x110000) if not 0xD800 <= c < 0xE000])))}
lc = {c for c, k in cat.items() if k in ('Lu', 'Ll', 'Lt')}
def rng(x):
    r = []
    for c in sorted(x):
        if r and r[-1][1] == c - 1: r[-1][1] = c
        else: r.append([c, c])
    return [f'{a:x}-{b:x}' if a != b else f'{a:x}' for a, b in r]
print('missing', len(lc - s), rng(lc - s)); print('extra', rng(s - lc))
