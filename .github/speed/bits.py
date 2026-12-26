# bits.py NAME=PROGRAM...: sums of the ids and the logits that tiny models give with every instruction set, to compare compilers and systems
import hashlib, json, os, sys, tempfile
sys.path.insert(0, 'engine/tests'); from tools import *
known = json.load(open('engine/tests/tiny/expected.json')); sha = lambda b: hashlib.sha1(b).hexdigest()[:10]
models = {n: (n,) for n in known['models']} | {'qwen4exp mixed': ('qwen4exp', 'mixed'), 'glm5-next mixed': ('glm5-next', 'Q8_0,Q4_0,IQ4_NL'), 'qwen3moe mixed': ('qwen3moe', 'Q4_K,Q5_K,Q6_K,Q3_K,Q2_K,IQ4_XS,IQ3_S,IQ3_XXS,IQ2_S,IQ2_XS,IQ2_XXS'), 'llama Q8_0,Q6_K': ('llama', 'Q8_0,Q6_K')}
programs = [a.split('=', 1) for a in sys.argv[1:]]
with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as d:
    ids = os.path.join(d, 'ids.txt'); open(ids, 'w').write(' '.join(map(str, known['prompt']))); out = os.path.join(d, 'logits')
    for name, how in models.items():
        pack = make(os.path.abspath(programs[0][1]), d, name.replace(' ', '_').replace(',', '_'), *how); model = sha(open(pack, 'rb').read())
        for isa in ('avx512', 'avxvnni', 'avx2', 'scalar'):
            for prog, path in programs:
                if os.path.exists(out): os.remove(out)
                code, text = run(os.path.abspath(path), 'eval', pack, '--ids', ids, '--gen', 32, '--ctx', 1024, '--threads', 1, '--ram', 1, '--draft', 0, '--echo', 0, '--logits', out, MK_ISA=isa)
                if kernels(text) != isa and code == 0: continue
                print(f'BITS {name}|{isa}|{model}|ids {sha(str(written(text)).encode())}|logits {sha(open(out, "rb").read()) if os.path.exists(out) else "none"}|{prog}' + (f' exit {code} {text[-200:]!r}' if code else ''), flush=True)
