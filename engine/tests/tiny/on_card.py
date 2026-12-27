# With a graphics card, or a program that acts as one: on_card.py PROGRAM [ARCH ...], or 'ARCH KIND', or 2/3 for the second third of all
# What random tiny models compute on it against its twin on the processor (MK_ISA=card), bit for bit, in passes of several lengths, and the self-test there.
import json, os, sys, tempfile
from concurrent.futures import ThreadPoolExecutor
here = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, os.path.dirname(here))
from tools import *
program = os.path.abspath(sys.argv[1]); known = json.load(open(os.path.join(here, 'expected.json'))); CARD = '--gpu', 'on', '--gpu-card', 0
def one(name):  # ARCH or 'ARCH KIND'
    arch = name.replace(' ', '-'); pack = make(program, d, arch, *name.split()); r = []
    def go(*a): return run(program, *a, '--ram', 1, '--threads', 2, MK_ISA='card')
    for chunk in (1, 5, 64):
        out = []
        for card in ((), CARD):
            f = os.path.join(d, f'{arch}-{chunk}-{len(card)}'); code, text = go('eval', pack, '--ids', ids, '--logits', f, '--chunk', chunk, '--gen', 12, '--ctx', 1024, *card)
            if code: return f'{arch:16} FAILED\n{text}'
            out.append((open(f, 'rb').read(), written(text))); os.remove(f)
        if ': 0.0 MB' in text or 'on ' not in text or arch == 'qwen4exp' and ' 0 whole' in text: return f'{arch:16} FAILED: nothing lies on the card\n{text}'
        r.append('same' if out[0][:2] == out[1][:2] else 'DIFFERENT')
    folder = os.path.join(d, arch + '-self'); os.mkdir(folder); code, text = go('selftest', pack, '--ids', ids, '--dir', folder, *CARD)
    beside = os.path.join(os.path.dirname(program), 'test_gpu_reading' + os.path.splitext(program)[1])
    if arch.startswith('qwen4exp') and os.path.exists(beside): r.append('here and there ' + ('DIFFERENT' if run(beside, pack, 0, 30, MK_ISA='card')[0] else 'same'))
    return f'{arch:16} passes of 1, 5, 64: {", ".join(r)}; self-test {"ok" if not code else "FAILED" + chr(10) + text}'
with tempfile.TemporaryDirectory() as d:
    ids = os.path.join(d, 'ids'); open(ids, 'w').write(' '.join(map(str, known['ids'])) if 'ids' in known else ' '.join(str(7 + i * 37 % 200) for i in range(120)))
    names = [*known['models'], 'qwen4exp mixed', 'qwen4exp many']; which = sys.argv[2:]
    if which and '/' in which[0]: k, n = map(int, which[0].split('/')); which = names[k - 1::n]
    with ThreadPoolExecutor(4) as p: results = list(p.map(one, which or names))
print('\n'.join(results)); sys.exit(any('FAILED' in r or 'DIFFERENT' in r for r in results))
