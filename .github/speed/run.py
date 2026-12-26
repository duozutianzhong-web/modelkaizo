# run.py MODEL.mkp ROUNDS NAME=PROGRAM[,VARIABLE=VALUE]...: the programs in turn; medians of tokens per second and CPU time, all in RAM and with experts from disk
import collections, os, re, statistics as st, subprocess, sys
model, rounds, programs = sys.argv[1], int(sys.argv[2]), [a.split('=', 1) for a in sys.argv[3:]]; ids = 'ids.txt'; open(ids, 'w').write(' '.join(str(3 + i * i * 7 % 250) for i in range(256)))
def run(*a, env={}):
    p = subprocess.Popen(a, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env={**os.environ, **env}); out = p.stdout.read().decode('utf-8', 'replace')
    if os.name == 'nt':
        import ctypes; p.wait(); t = [ctypes.c_ulonglong() for _ in range(4)]; ctypes.windll.kernel32.GetProcessTimes(ctypes.c_void_p(int(p._handle)), *map(ctypes.byref, t)); cpu = (t[2].value + t[3].value) / 1e7
    else: _, code, u = os.wait4(p.pid, 0); p.returncode = os.waitstatus_to_exitcode(code); cpu = u.ru_utime + u.ru_stime
    if p.returncode: sys.exit(f'{a} exit {p.returncode}\n{out}')
    return out, cpu
r = collections.defaultdict(list); ids_of = {}; cases = [('RAM', ('--ram', '3')), ('disk', ('--ram', '0.6'))]
for _ in range(rounds):
    for case, opt in cases:
        for name, prog in programs:
            prog, *env = prog.split(','); env = dict(e.split('=') for e in env); cmd = (os.path.abspath(prog), 'eval', model, '--ids', ids, '--ctx', '1024', '--threads', '4', *opt)
            _, base = run(*cmd, env=env); out, cpu = run(*cmd, '--gen', '129', '--echo', '0', env=env); speed = [float(x) for x in re.findall(r'([\d.]+) tok/s', out)]
            made = re.search('gen:.*', out)[0]; kern = re.search(r'kernels (\w+)', out)[1]
            if ids_of.setdefault(kern, made) != made: print('DIFFERENT IDS', case, name)
            share = [float(x) for x in re.findall(r'([\d.]+)% from RAM', out)][-1]; wait = float(re.findall(r'waiting for SSD ([\d.]+)', out)[-1]); r[case, name].append((speed[0], speed[-1], (cpu - base) / 128 * 1000, share, wait))
print(out)
for (case, name), v in sorted(r.items()): m = [st.median(x) for x in zip(*v)]; print(f'SPEED {case:5} {name:14} prompt {m[0]:7.1f} tok/s  writing {m[1]:7.2f} tok/s ({min(x[1] for x in v):.2f}-{max(x[1] for x in v):.2f})  CPU {m[2]:6.1f} ms/token  experts from RAM {m[3]:.0f}%  waiting {m[4]:.1f} ms/token  {kern}')
