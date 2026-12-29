# The same model must write the same tokens however it is computed: sweep.py PROGRAM [PART/PARTS]
# Tiny models in the weight formats of real ones run with every instruction set of this machine and changing numbers of threads, batch
# sizes, RAM budgets and ways of guessing. Every two settings occur together at least once, but as many threads as there may be cores
# and more than that only once for each model, as that takes long. With one instruction set the logits must be the same to the last bit.
# Between two of them they may differ a little, as they add in another order; that is compared with float32 weights only, since for the
# other formats inputs are rounded to 8 bits, where the smallest difference can become a whole step.
# PART/PARTS, like 2/2: only the second half of the models.
import itertools, json, os, sys, tempfile, numpy as np
here = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, os.path.dirname(here))
from tools import *
program = os.path.abspath(sys.argv[1]); known = json.load(open(os.path.join(here, 'expected.json'))); GEN = 32
models = {'qwen4exp': ('qwen4exp', 'mixed'), 'glm5-next': ('glm5-next', 'Q8_0,Q4_0,IQ4_NL'), 'qwen3moe': ('qwen3moe', 'Q4_K,Q5_K,Q6_K,Q3_K,Q2_K,IQ4_XS,IQ3_S,IQ3_XXS,IQ2_S,IQ2_XS,IQ2_XXS'), 'gemma4': ('gemma4', 'guess'), 'gemma4-moe': ('gemma4-moe', 'guess'), 'muse-glimmer': ('muse-glimmer', 'Q4_K,Q8_0', '512', 'guess'), 'gpt-oss': ('gpt-oss', 'Q8_0,MXFP4'), 'llama, streamed': ('llama', 'Q8_0,Q6_K', '4096')}
part, parts = map(int, (sys.argv[2] if len(sys.argv) > 2 else '1/1').split('/')); models = dict(list(models.items())[part - 1::parts])
guessing = {'as usual': [], 'always': ['--always', 1], 'never': ['--draft', 0, '--echo', 0]}

def pairs(options):  # rows with one of each option, few of them, but such that every two values meet
    left = {((i, a), (j, b)) for (i, x), (j, y) in itertools.combinations(enumerate(options), 2) for a in x for b in y}; every = list(itertools.product(*options))
    while left: row = max(every, key=lambda r: sum(p in left for p in itertools.combinations(enumerate(r), 2))); left -= set(itertools.combinations(enumerate(row), 2)); yield row
with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as d:
    ids = os.path.join(d, 'ids.txt'); open(ids, 'w').write(' '.join(map(str, known['prompt']))); few = os.path.join(d, 'few.txt'); open(few, 'w').write(' '.join(map(str, known['prompt'][:50]))); word = os.path.join(d, 'word.txt'); open(word, 'w').write('1'); count = itertools.count()
    def go(pack, isa, threads, batch, mb, guess, gen=GEN):  # with fewer tokens where they take 30 times as long
        out = os.path.join(d, f'logits{next(count)}'); code, text = run(program, 'eval', pack, '--ids', few if isa == 'scalar' else ids, '--gen', gen, '--ctx', 1024, '--threads', threads, '--batch', 256, '--chunk', batch, '--ram', mb / 1000, '--logits', out, *guessing[guess], MK_ISA=isa); logits = b''
        if os.path.exists(out): logits = open(out, 'rb').read(); os.remove(out)
        return code, text, written(text), logits
    def least(pack, isa):  # the smallest budget it accepts
        low, high = 0, 1000
        while high - low > 0.25: mid = (low + high) / 2; ok = run(program, 'eval', pack, '--ids', word, '--ctx', 1024, '--threads', 1, '--batch', 256, '--ram', mid / 1000, MK_ISA=isa)[0] == 0; low, high = (low, mid) if ok else (mid, high)
        return high
    def prepare(name):
        pack = make(program, d, name, *models[name]); return pack, {isa: least(pack, isa) for isa in here_isas}, {isa: go(pack, isa, 1, 256, 1000, 'as usual') for isa in here_isas}
    def across(arch):
        pack = make(program, d, arch + ' float32', arch); got = [go(pack, isa, 1, 256, 1000, 'never', 1) for isa in here_isas]; logits = [np.frombuffer(x[3], np.float32) for x in got]; same = min(x.size for x in logits); first, *others = (x[:same] for x in logits)
        return all(x[0] == 0 for x in got) and first.size > 0, max((np.abs(x - first).max() for x in others), default=0) / np.abs(first).max()
    check = Checks(); work = []; plain = make(program, d, 'x', 'llama'); here_isas = [isa for isa in isas if kernels(run(program, 'eval', plain, '--ids', ids, '--ctx', 1024, '--threads', 1, MK_ISA=isa)[1]) == isa]
    kinds = list(dict.fromkeys(m[0] for m in models.values()))
    for arch, (ran, far) in zip(kinds, at_once([lambda a=a: across(a) for a in kinds])): check(ran and far < 1e-3, f'{arch}: nearly the same logits on {", ".join(here_isas)}', far)
    for name, (pack, budget, firsts) in zip(models, at_once([lambda n=n: prepare(n) for n in models])):
        broken = [one[1] for one in firsts.values() if one[0] or not one[2] or not one[3]]; check(not broken, name + ' runs', '\n'.join(broken))
        if broken: continue
        if 'guess' in models[name]: least_one = go(pack, here_isas[0], 1, 256, 1000, 'always'); check('guesses:' in least_one[1], name + ' guesses', least_one[1])
        for row in [*pairs([here_isas, (1, 2, 3), (256, 1, 3, 16, 100), ('least', 'little', 'enough'), list(guessing)]), (here_isas[0], 4, 100, 'least', 'always'), (here_isas[0], 7, 16, 'little', 'as usual')]: work.append((name, pack, firsts[row[0]], (*row[:3], {'least': budget[row[0]], 'little': budget[row[0]] + 0.3 * os.path.getsize(pack) / 1e6, 'enough': 1000}[row[3]], row[4])))
    for (name, pack, first, row), r in zip(work, at_once([lambda w=w: go(w[1], *w[3]) for w in work])):
        ok = r[0] == 0 and r[2:] == first[2:]; what = '{}: {}, {} threads, batches of {}, {:.1f} MB, guessing {}'.format(name, *row)
        if not ok: check(False, what, r[1] if r[0] or r[2] != first[2] else 'the logits differ')
    check(work and not check.bad, f'{len(work)} ways to compute them')
sys.exit(check.bad != 0)
