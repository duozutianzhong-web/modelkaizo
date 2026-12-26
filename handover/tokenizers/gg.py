import sys; sys.path.insert(0, sys.argv[1]); import gguf, collections
for p in sys.argv[2:]:
    g = gguf.GGUFReader(p); f = g.fields; s = lambda k: bytes(f[k].parts[f[k].data[0]]).decode() if k in f else None
    ty = [int(f['tokenizer.ggml.token_type'].parts[i][0]) for i in f['tokenizer.ggml.token_type'].data] if 'tokenizer.ggml.token_type' in f else []; tk = f['tokenizer.ggml.tokens']
    print(p.split('vocab-')[-1], s('general.architecture'), s('tokenizer.ggml.model'), s('tokenizer.ggml.pre'), len(tk.data), collections.Counter(ty), [bytes(tk.parts[tk.data[i]]).decode() for i, t in enumerate(ty) if t == 4][:12])
