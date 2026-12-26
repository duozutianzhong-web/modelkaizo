# fromjson.py SRC DAT NAME RULE: a .mkp directory straight from tokenizer.json, for repositories the converter refuses
import sys, json, lzma, re; sys.path.insert(0, sys.argv[1]); import mkp
D, name, rule = sys.argv[2:5]; j = json.load(lzma.open(f'{D}/{name}.json.xz')); m = j['model']; uni = m['type'] == 'Unigram'
v = {t: i for i, (t, _) in enumerate(m['vocab'])} if uni else dict(m['vocab']); add = {a['id']: a for a in j['added_tokens']}; n = max(list(v.values()) + list(add)) + 1
tokens = ['[PAD%d]' % i for i in range(n)]; types = [5] * n
for t, i in v.items(): tokens[i] = t; types[i] = 6 if uni and re.fullmatch(r'<0x[0-9A-F]{2}>', t) else 1
for i, a in add.items(): tokens[i] = a['content']; types[i] = 3 if a['special'] or re.fullmatch(r'<[|｜].*[|｜]>', a['content']) else 4
d = dict(ints={'add_bos_token': [0]}, texts={'architecture': b'llama', 'tokenizer': b'llama' if uni else b'gpt2', 'splitting': rule.encode()}, tokens=tokens, types=types, scores=[s for _, s in m['vocab']] + [0.0] * (n - len(v)) if uni else [], merges=[x if isinstance(x, str) else ' '.join(x) for x in m.get('merges', [])])
if uni: types[m['unk_id']] = 2
lzma.open(f'{D}/{name}.mkp.xz', 'wb', preset=4).close(); mkp.write('/dev/shm/mktok-x.mkp', d); import os
lzma.open(f'{D}/{name}.mkp.xz', 'wb', preset=4).write(open('/dev/shm/mktok-x.mkp', 'rb').read()); os.remove('/dev/shm/mktok-x.mkp'); print(name, n, len(d['merges']), {k: types.count(k) for k in set(types)}, [tokens[i] for i in add if types[i] == 4][:30])
