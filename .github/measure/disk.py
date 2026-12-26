# disk.py NAME=PROGRAM...: programs that probe.py has changed, in turn: how long an answer takes, and what it spends on each file. Medians.
import os, random, re, statistics as st, sys, tempfile
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'engine', 'tests'))
from tools import *
programs = [a.split('=', 1) for a in sys.argv[1:]]; got, spent = {}, {}
with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as d:
    for arch in ('qwen4exp', 'glm5-next', 'qwen35', 'llama'):
        pack = make(os.path.abspath(programs[0][1]), d, arch, arch); ids = {}; i = 0
        for start in range(7):
            for name, program in programs if start % 2 else programs[::-1]:
                sums = []
                with Server(os.path.abspath(program), pack, os.path.join(d, f'{arch}-{name}'), '--ctx', '4096', '--search', 'off') as s:
                    for nth in range(3):
                        e = s.say(ids.get(name, ''), f'question {start} {nth} ' + ' '.join(f'w{(start * 3 + nth) * k % 997}' for k in range(20)), max_tokens=60); ids[name] = e.id; e = e.done; time.sleep(0.3)
                        got.setdefault((arch, name, 'first' if nth == 0 else 'later'), []).append((e['read_seconds'] * 1000 / max(1, e['read_tokens']), e['seconds'] * 1000 / max(1, e['tokens'])))
                    part, nth = '', -1
                    for l in s.words().splitlines():
                        m = re.fullmatch(r'PROBE (- )?(.+?): ([\d.]+) (\d+)|PROBE (answer|store) ([\d.]+)', l)
                        if not m: continue
                        if m[5]: part = m[5]; nth += part == 'answer'
                        else: spent.setdefault((arch, name, 'first' if nth == 0 else 'later', part, m[2]), []).append((float(m[3]), int(m[4])))
for (arch, name, nth), v in got.items(): r, w = (st.median(x) for x in zip(*v)); print(f'DISK {arch:10} {name:8} {nth}: reading {r:7.3f} ms, writing {w:7.3f} ms a token')
for (arch, name, nth, part, what), v in sorted(spent.items()): t, k = (st.median(x) for x in zip(*v)); t < 0.3 or print(f'DISK {arch:10} {part:6} {nth} {what:22} {name:8} {t:8.2f} ms {k:5.0f} times')
