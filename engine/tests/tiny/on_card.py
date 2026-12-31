# With a graphics card, or a program that acts as one: on_card.py PROGRAM [ARCH ...], or 'ARCH KIND', or 2/3 for the second third of all
# What random tiny models compute on it against its twin on the processor (MK_ISA=card), bit for bit, in passes of several lengths, and the self-test there.
import json, os, sys, tempfile, time
from concurrent.futures import ThreadPoolExecutor
here = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, os.path.dirname(here))
from tools import *
sys.stdout.reconfigure(errors='backslashreplace')  # a window of Windows cannot show everything a tiny model writes
program = os.path.abspath(sys.argv[1]); known = json.load(open(os.path.join(here, 'expected.json'))); CARD = '--gpu', 'on', '--gpu-card', 0
WHOLE = 'llama', 'qwen2', 'qwen3', 'qwen3moe', 'gemma3', 'glm4moe', 'granitemoe', 'phi3', 'qwen4exp', 'mistral3', 'muse-glimmer', 'gemma4', 'gemma4-moe', 'gpt-oss', 'flint', 'lfm2', 'lfm2moe'  # layers of these run there whole, not just their products
EXPERTS = 'gemma4-moe Q4_0 many', 'gemma4-moe Q6_K', 'gpt-oss Q4_K', 'gpt-oss Q8_0', 'gpt-oss MXFP4', 'qwen3moe Q5_K', 'granitemoe Q4_K'  # and of these the experts, too
GUESSES = 'gemma4-moe guess',  # and of these the small model that guesses, as it looks through all words
APART = 'gemma4-moe Q4_K,Q4_0', 'gpt-oss Q8_0,Q4_0'  # here gate and up of an expert differ in layout: their layers run there, the experts stay on the processor
def one(name):  # ARCH or 'ARCH KIND'
    arch = name.replace(' ', '-'); pack = make(program, d, arch, *name.split()); r = []
    def go(*a): return run(program, *a, '--ram', 1, '--threads', 2, MK_ISA='card')
    for chunk in (1, 5, 64):
        out = []
        for card in ((), CARD):
            f = os.path.join(d, f'{arch}-{chunk}-{len(card)}'); code, text = go('eval', pack, '--ids', ids, '--logits', f, '--chunk', chunk, '--gen', 12, '--ctx', 1024, *card)
            if code: return f'{arch:16} FAILED\n{text}'
            out.append((open(f, 'rb').read(), written(text))); os.remove(f)
        if ': 0.0 MB' in text or 'on ' not in text or name.split()[0] in WHOLE and ' 0 whole' in text or (name in GUESSES) != (', the guesser' in text) or (name in EXPERTS) == ('places for 0 experts' in text) and name in EXPERTS + APART: return f'{arch:16} FAILED: nothing lies on the card\n{text}'
        r.append('same' if out[0][:2] == out[1][:2] else 'DIFFERENT')
    folder = os.path.join(d, arch + '-self'); os.mkdir(folder); start = time.time(); code, text = go('selftest', pack, '--ids', ids, '--dir', folder, *CARD); took = time.time() - start
    def beside(name, *a):  # one of the tests that need a model, if it has been made
        at = os.path.join(os.path.dirname(program), name + os.path.splitext(program)[1]); return ['DIFFERENT' if run(at, pack, *a, MK_ISA='card')[0] else 'same'] if os.path.exists(at) else []
    if arch.startswith('qwen4exp'): r += ['here and there ' + x for x in beside('test_gpu_reading', 0, 30)]
    if name in EXPERTS: r += ['long texts ' + x for x in beside('test_gpu_long', 0, 20)]
    if arch == 'qwen4exp-many': r += ['with a small card ' + x for x in beside('test_gpu_reading', 1, 20, 72, 8192, 4)]  # so small that experts lie where the attention memory grows and where others work in between
    if arch in ('qwen4exp-many', 'qwen4exp-eight'): r += ['whole and in parts ' + x for x in beside('test_gpu_pass', 60, 1024, 40)]
    if arch == 'qwen4exp-many': pack = make(program, d, 'qwen4exp-crowd', 'qwen4exp', 'crowd'); r += ['a jump and a card that breaks ' + x for x in beside('test_gpu_reading', 1, 0, 130, 3072, 4)]
    return f'{arch:16} passes of 1, 5, 64: {", ".join(r)}; self-test {"ok" if not code else f"FAILED ({code})" + chr(10) + text} in {took:.0f} s'
with tempfile.TemporaryDirectory() as d:
    ids = os.path.join(d, 'ids'); open(ids, 'w').write(' '.join(map(str, known['ids'])) if 'ids' in known else ' '.join(str(7 + i * 37 % 200) for i in range(120)))
    names = [*known['models'], *EXPERTS, *GUESSES, 'qwen4exp mixed', 'qwen4exp many', 'qwen4exp eight', *APART]; which = sys.argv[2:]
    if which and '/' in which[0]: k, n = map(int, which[0].split('/')); which = names[k - 1::n]
    slow = [x for x in which if ' ' in x and os.name == 'nt' and '/' in ''.join(sys.argv[2:])]  # with the only software card for Windows each takes longer than all others together
    if slow: which = [x for x in which if x not in slow]; print(f'{slow}: by themselves, see card-long.yml')
    results = []
    with ThreadPoolExecutor(4) as p:
        for r in p.map(one, which or names): results.append(r); print(r, flush=True)
sys.exit(any('FAILED' in r or 'DIFFERENT' in r for r in results))
