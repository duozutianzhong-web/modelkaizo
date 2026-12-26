# kern.py ROUNDS NAME=PROGRAM...: what the kernels take, the programs in turn; the others as a share of the first
import collections, hashlib, os, statistics as st, subprocess, sys
programs = [a.split('=', 1) for a in sys.argv[2:]]; t = collections.defaultdict(list); bits = {}
for k in range(int(sys.argv[1])):
    for name, prog in programs[::-1] if k % 2 else programs:
        p = subprocess.run([os.path.abspath(prog)], capture_output=True, text=True)
        if p.returncode: print(name, 'exit', p.returncode, p.stderr[-300:])
        for l in p.stdout.splitlines():
            _, isa, what, ns, h = l.split(); t[isa, what, name].append(float(ns)); bits.setdefault((isa, what), {}).setdefault(name, h)
first = programs[0][0]; shares = collections.defaultdict(list)
print(f'KERN {"":32} {first:>9}', *(f'{n:>7}' for n, _ in programs[1:]))
for isa, what in bits:
    base = st.median(t[isa, what, first]); row = []
    for n, _ in programs[1:]:
        r = st.median(t[isa, what, n]) / base if t[isa, what, n] else float('nan'); row.append(f'{r:7.2f}'); shares[isa, n].append(r)
    other = [n for n, h in bits[isa, what].items() if h != bits[isa, what][first]]
    print(f'KERN {isa:8} {what:23} {base:9.4f}', *row, *(['other bits: ' + ' '.join(other)] if other else []))
for (isa, n), r in shares.items(): print(f'KERN {isa:8} {n:8} geometric mean {st.geometric_mean(r):.2f}')
for isa in dict.fromkeys(i for i, _ in bits):
    for n, _ in programs: print(f'KERN {isa:8} {n:8} all bits', hashlib.sha1(' '.join(f'{w} {h.get(n)}' for (i, w), h in sorted(bits.items()) if i == isa and not w.startswith('vision')).encode()).hexdigest()[:12])
