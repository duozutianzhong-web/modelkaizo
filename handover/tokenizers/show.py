import sys; sys.path.insert(0, sys.argv[1]); import mkp, collections
for p in sys.argv[2:]:
    d = mkp.read(p); t = d['texts']; print(p, {k: v for k, v in t.items() if k in ('architecture', 'tokenizer', 'splitting', 'name')}, {k: v for k, v in d['ints'].items() if 'token' in k or 'space' in k}, len(d['tokens']), len(d['merges']), collections.Counter(d['types']))
    print([d['tokens'][i].decode() for i, x in enumerate(d['types']) if x == 4][:60])
