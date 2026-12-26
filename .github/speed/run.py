# run.py MODEL ROUNDS NAME=PROGRAM...: the programs in turn, writing with the model all in RAM. A name that ends in "small": Linux without large pages. "wsl": the
# program PROGRAM inside WSL, where the model lies in /m.mkp.
import collections, ctypes, os, re, statistics as st, subprocess, sys, threading, time
model, rounds, programs = sys.argv[1], int(sys.argv[2]), [a.split('=', 1) for a in sys.argv[3:]]; open('ids.txt', 'w', newline='').write(' '.join(str(3 + i * i * 7 % 250) for i in range(256)))
large = {}
def run(name, prog, threads):
    wsl = name == 'wsl'; cmd = (['wsl', '-d', 'lin', '--exec'] if wsl else []) + [prog if wsl else os.path.abspath(prog), 'eval', '/m.mkp' if wsl else model, '--ids', '/ids.txt' if wsl else 'ids.txt', '--ctx', '1024', '--ram', '3', '--threads', str(threads), '--gen', '257', '--echo', '0']
    small = (lambda: ctypes.CDLL(None).prctl(41, 1, 0, 0, 0)) if name.endswith('small') else None
    p = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, preexec_fn=small) if small else subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if name not in large and sys.platform == 'linux':
        def look():
            for _ in range(200):
                try: large[name] = max(large.get(name, 0), int(re.search(r'AnonHugePages: *(\d+)', open(f'/proc/{p.pid}/smaps_rollup').read())[1]) // 1024)
                except (OSError, TypeError): return
                time.sleep(0.02)
        t = threading.Thread(target=look); t.start()
    out = p.stdout.read().decode('utf-8', 'replace'); cpu = 0
    if os.name == 'nt': p.wait(); t = [ctypes.c_ulonglong() for _ in range(4)]; ctypes.windll.kernel32.GetProcessTimes(ctypes.c_void_p(int(p._handle)), *map(ctypes.byref, t)); cpu = (t[2].value + t[3].value) / 1e7; m = (ctypes.c_size_t * 9)(); ctypes.WinDLL('psapi').GetProcessMemoryInfo(ctypes.c_void_p(int(p._handle)), m, ctypes.sizeof(m)); peak = m[1] / 1e6
    else: _, code, u = os.wait4(p.pid, 0); p.returncode = os.waitstatus_to_exitcode(code); cpu = u.ru_utime + u.ru_stime; peak = u.ru_maxrss / 1e3
    if p.returncode: sys.exit(f'{cmd} exit {p.returncode}\n{out}')
    speed = [float(x) for x in re.findall(r'([\d.]+) tok/s', out)]; return speed[0], speed[-1], cpu, re.search('gen:.*', out)[0], re.search(r'kernels (\w+)', out)[1], peak
r = collections.defaultdict(list); ids = {}
for k in range(rounds):
    for threads in (0, 1, 2, 4):  # 0: as many as it finds worth it
        for name, prog in programs if k % 2 == 0 else programs[::-1]:
            v = run(name, prog, threads); r[threads, name].append(v)
            if ids.setdefault(v[4], v[3].strip()) != v[3].strip(): print('DIFFERENT IDS', name, threads)
first = programs[0][0]
for (threads, name), v in sorted(r.items()):
    w = [x[1] for x in v]; q = st.quantiles(w, n=4); same = [100 * (a[1] / b[1] - 1) for a, b in zip(v, r[threads, first])]; e = st.quantiles(same, n=4)
    print(f'SPEED {threads} threads {name:12} prompt {st.median(x[0] for x in v):6.1f}  writing {st.median(w):7.2f} tok/s ({q[0]:.1f}-{q[2]:.1f})  against {first} in the same round {st.median(same):+5.1f} % ({e[0]:+.1f} to {e[2]:+.1f})  CPU {st.median(x[2] for x in v):5.2f} s  {v[0][4]}  large pages {large.get(name, "?")} MB  peak RSS {max(x[5] for x in v):.0f} MB')
