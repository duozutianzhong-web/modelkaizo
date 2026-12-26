# busy.py MODEL.mkp ROUNDS NAME=PROGRAM...: an answer of the server and another program that keeps every core busy, each alone and both together
import multiprocessing as mp, os, re, statistics as st, sys, tempfile, time
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'engine', 'tests'))
def priority(handle=None, to=None):  # 32 normal, 16384 below normal
    if os.name != 'nt': return 0
    import ctypes; k = ctypes.windll.kernel32; k.GetCurrentProcess.restype = ctypes.c_void_p; h = ctypes.c_void_p(handle or k.GetCurrentProcess())
    if to: k.SetPriorityClass(h, to)
    return k.GetPriorityClass(h)
def work(n):  # a fixed amount, as a program that somebody started by hand
    priority(to=32); x = 0
    for i in range(n): x = (x * 31 + i) & 0xffffffff
    return x
def other(n, k):
    t = time.perf_counter(); p = [mp.Process(target=work, args=(n,)) for _ in range(k)]; [x.start() for x in p]; [x.join() for x in p]; return time.perf_counter() - t
if __name__ == '__main__':
    from tools import *
    import threading
    model, rounds, programs = sys.argv[1], int(sys.argv[2]), [a.split('=', 1) for a in sys.argv[3:]]; k = os.cpu_count(); n = 20_000_000; got = {}
    print('BUSY priority class this script was started with:', priority(), 'cores', k)
    note = lambda what, x: got.setdefault(what, []).append(x)
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as d:
        for r in range(rounds):
            note('other program alone: s', other(n, k))
            for name, program in programs if r % 2 == 0 else programs[::-1]:
                s = Server(os.path.abspath(program), model, os.path.join(d, f'{name}{r}'), '--ctx', '2048', '--search', 'off', threads=0)
                a = s.say('', 'one two three', max_tokens=100).done; note(f'{name}, engine alone: tok/s', a['tokens'] / a['seconds'])
                over = threading.Event(); speeds = []
                def talk():
                    while not over.is_set():
                        x = s.say('', 'one two three', max_tokens=40).done
                        if not over.is_set(): speeds.append((x['tokens'], x['seconds']))
                t = threading.Thread(target=talk); t.start(); time.sleep(1); speeds.clear(); note(f'{name}, both: class of the engine', priority(int(getattr(s.p, '_handle', 0)))); at = time.time(); note(f'{name}, both: other program s', other(n, k)); to = time.time(); over.set(); t.join(); s.end()
                crew = [int(x) for x, when in re.findall(r'CREW (\d+) (\d+)', s.words()) if at < int(when) / 1000 < to]
                if crew: note(f'{name}, both: threads, mean', st.mean(crew)); note(f'{name}, both: threads at the end', crew[-1])
                if speeds: note(f'{name}, both: tok/s', sum(x[0] for x in speeds) / sum(x[1] for x in speeds))
                s.said.close()
    for what, v in sorted(got.items()): print(f'BUSY {what:36} median {st.median(v):7.2f}   ' + ' '.join(f'{x:.2f}' for x in v))
