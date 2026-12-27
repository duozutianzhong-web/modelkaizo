# With a graphics card, or a program that acts as one: on_card.py PROGRAM [ARCH ...]
# What random tiny models compute on it against its twin on the processor (MK_ISA=card), bit for bit, in passes of several lengths, and the self-test there.
import json, os, sys, tempfile
from concurrent.futures import ThreadPoolExecutor
here = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, os.path.dirname(here))
from tools import *
program = os.path.abspath(sys.argv[1]); known = json.load(open(os.path.join(here, 'expected.json'))); CARD = '--gpu', 'on', '--gpu-card', 0
def one(arch):
    pack = make(program, d, arch, arch); r = []
    def go(*a): return run(program, *a, '--ram', 1, '--threads', 2, MK_ISA='card')
    for chunk in (1, 5, 64):
        out = []
        for card in ((), CARD):
            f = os.path.join(d, f'{arch}-{chunk}-{len(card)}'); code, text = go('eval', pack, '--ids', ids, '--logits', f, '--chunk', chunk, '--gen', 12, '--ctx', 1024, *card)
            if code: return f'{arch:16} FAILED\n{text}'
            out.append((open(f, 'rb').read(), written(text))); os.remove(f)
        if ': 0.0 MB' in text or 'on ' not in text or arch == 'qwen4exp' and (' 0 whole' in text or ' for 0 experts' in text or ' 0.0% on the graphics card' in text.split('gen:')[-1]): return f'{arch:16} FAILED: nothing lies on the card\n{text}'
        r.append('same' if out[0][:2] == out[1][:2] else 'DIFFERENT')
    if arch == 'qwen4exp':  # with places for a few experts only, and a text whose second half needs others
        for chunk in (1, 5):
            out = []; long = os.path.join(d, 'long'); open(long, 'w').write(' '.join(str(7 + i % 5 if i < 150 else 100 + i % 7) for i in range(300)))
            for card in ((), ('--gpu', 0.0605, '--gpu-card', 0)):
                f = os.path.join(d, f'{arch}-few-{chunk}-{len(card)}'); code, text = go('eval', pack, '--ids', long, '--logits', f, '--chunk', chunk, '--ctx', 1024, *card)
                if code: return f'{arch:16} FAILED\n{text}'
                out.append(open(f, 'rb').read())
            if chunk == 1 and '(0 exchanged' in text or ' 0.0% from RAM' in text: return f'{arch:16} FAILED: nothing changed places\n{text}'
            r.append('same with few' if out[0] == out[1] else 'DIFFERENT')
    folder = os.path.join(d, arch + '-self'); os.mkdir(folder); code, text = go('selftest', pack, '--ids', ids, '--dir', folder, *CARD)
    return f'{arch:16} passes of 1, 5, 64: {", ".join(r)}; self-test {"ok" if not code else "FAILED" + chr(10) + text}'
with tempfile.TemporaryDirectory() as d:
    ids = os.path.join(d, 'ids'); open(ids, 'w').write(' '.join(map(str, known['ids'])) if 'ids' in known else ' '.join(str(7 + i * 37 % 200) for i in range(120)))
    with ThreadPoolExecutor(4) as p: results = list(p.map(one, sys.argv[2:] or list(known['models'])))
print('\n'.join(results)); sys.exit(any('FAILED' in r or 'DIFFERENT' in r for r in results))
