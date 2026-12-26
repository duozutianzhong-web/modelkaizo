# vocabulary GGUF -> directory of a .mkp, the way pack.cpp does it
import sys; sys.path[:0] = [sys.argv[1], sys.argv[2]]; import mkp, gguf
g = gguf.GGUFReader(sys.argv[3]); F = g.fields; has = lambda k: k in F
def strs(k): f = F[k]; return [bytes(f.parts[i]) for i in f.data]
def one(k): f = F[k]; v = f.parts[f.data[0]]; return bytes(v) if f.types[0] == gguf.GGUFValueType.STRING else v[0]
def nums(k): f = F[k]; return [f.parts[i][0] for i in f.data]
P = 'tokenizer.ggml.'
d = dict(ints={}, texts={'architecture': one('general.architecture')}, tokens=strs(P+'tokens'), merges=strs(P+'merges') if has(P+'merges') else [], types=[int(x) for x in nums(P+'token_type')] if has(P+'token_type') else [], scores=[float(x) for x in nums(P+'scores')] if has(P+'scores') else [])
for k, n in {P+'model': 'tokenizer', P+'pre': 'splitting', 'tokenizer.chat_template': 'chat_template', 'general.name': 'name'}.items():
    if has(k): d['texts'][n] = one(k)
for k in ('eos_token_id', 'eot_token_id', 'bos_token_id', 'add_bos_token', 'add_space_prefix'):
    if has(P+k): d['ints'][k] = [int(one(P+k))]
mkp.write(sys.argv[4], d)
print({k: v for k, v in d['texts'].items() if k != 'chat_template'}, d['ints'], len(d['tokens']), len(d['merges']), 'scores', len(d['scores']), 'added', sum(t == 4 for t in d['types']))
