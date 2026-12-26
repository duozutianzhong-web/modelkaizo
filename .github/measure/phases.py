# phases.py PROGRAM PROBE NAME: tiny models with one thread: `eval` against `serve`, the first question after a start against later ones, and
# where the time goes, with a program that probe.py has changed. Medians; milliseconds.
import os, random, re, statistics as st, sys, tempfile
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'engine', 'tests'))
from tools import *
program, probe = map(os.path.abspath, sys.argv[1:3]); name = sys.argv[3]; seen, spent = {}, {}
def used(p):  # user and kernel time, page faults, RAM in MB
    if os.name != 'nt': f = open(f'/proc/{p.pid}/stat').read().rsplit(')', 1)[1].split(); return int(f[11]) * 10, int(f[12]) * 10, int(f[7]), int(f[21]) * 4096 / 1e6
    import ctypes; from ctypes import wintypes as w
    t = [ctypes.c_ulonglong() for _ in range(4)]; h = ctypes.c_void_p(int(p._handle)); ctypes.windll.kernel32.GetProcessTimes(h, *map(ctypes.byref, t))
    class C(ctypes.Structure): _fields_ = [('cb', w.DWORD), ('faults', w.DWORD)] + [(f'x{i}', ctypes.c_size_t) for i in range(8)]
    c = C(); c.cb = ctypes.sizeof(c); ctypes.windll.psapi.GetProcessMemoryInfo(h, ctypes.byref(c), c.cb); return t[3].value / 1e4, t[2].value / 1e4, c.faults, c.x1 / 1e6
with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as d:
    for arch in ('qwen4exp', 'glm5-next', 'qwen35', 'llama'):
        pack = make(program, d, arch, arch); n = 60
        for prog in (program, probe):
            id = ''; i = 0; rows = seen if prog == program else {}
            for start in range(6):
                with Server(prog, pack, os.path.join(d, f'chats-{arch}-{prog == probe}'), '--ctx', '4096', '--search', 'off') as s:
                    for nth in ('after a start', 'second', 'third'):
                        a = used(s.p); e = s.say(id, f'question {i} ' + ' '.join(f'w{k * i % 997}' for k in range(20)), max_tokens=60); id = e.id; e = e.done; i += 1; time.sleep(0.3); b = used(s.p); n = int(e['read_tokens'])
                        rows.setdefault((arch, nth), []).append((e['read_tokens'], e['read_seconds'] * 1000, e['tokens'], e['seconds'] * 1000, b[0] - a[0], b[1] - a[1], b[2] - a[2], b[3]))
                    if prog == probe:
                        nth = -1; part = ''; sums = {}
                        for l in s.words().splitlines():
                            m = re.fullmatch(r'PROBE (- )?(.+?):? ([\d.]+)(?: (\d+))?', l)
                            if not m: continue
                            if not m[1]: part = m[2]; nth += part == 'answer'; sums[nth, part, ''] = (float(m[3]), 1)
                            else: sums[nth, part, m[2]] = (float(m[3]), int(m[4]))
                        for (nth, part, what), v in sums.items(): spent.setdefault((arch, 'first' if nth == 0 else 'later', part, what), []).append(v)
        ids = os.path.join(d, 'ids'); open(ids, 'w').write(' '.join(str(random.Random(1).randrange(3, 250)) for _ in range(n)))
        for _ in range(6):
            text = run(program, 'eval', pack, '--ids', ids, '--gen', 60, '--ram', 1, '--ctx', 4096, '--threads', 1)[1]; r = [float(x) for x in re.findall(r'([\d.]+) tok/s', text)]; seen.setdefault((arch, 'eval'), []).append((n, 1000 * n / r[0], 60, 60000 / r[-1], 0, 0, 0, 0))
for (arch, nth), v in seen.items(): print(name, 'PHASE {:10} {:14} read {:4.0f} tokens {:7.1f} ms   wrote {:3.0f} in {:6.1f} ms   user {:6.0f} ms  kernel {:6.0f} ms  faults {:7.0f}  RAM {:5.0f} MB'.format(arch, nth, *(st.median(x) for x in zip(*v))))
for (arch, nth, part, what), v in spent.items(): t, k = (st.median(x) for x in zip(*v)); t < 0.3 or print(name, f'PROBE {arch:10} {nth:6} {part:7}{" - " + what if what else "":18} {t:8.2f} ms  {k:4.0f} times')
