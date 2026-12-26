# prove.py PROGRAM VARIANTS : damaged model files; how often does the program crash, hang or take much memory?
import os, random, resource, signal, struct, subprocess, sys, time, collections
prog, n = sys.argv[1], int(sys.argv[2]); d = 'prove-tmp'; os.makedirs(d, exist_ok=True); ids = 'tiny/ids.txt'
where = {'llama.mkp': None, 'deepseek2.mkp': None, 'glm5-next.mkp': None, 'qwen4-float.mkp': None, 'llama.gguf': 8352, 'granitemoe.gguf': 9248}
total = collections.Counter()
for f, head in where.items():
    whole = open('tiny/' + f, 'rb').read(); r = random.Random(7); c = collections.Counter(); first = {}
    if head is None: a, l = struct.unpack('<QQ', whole[8:24]); b = a + l
    else: a, b = 0, head
    for i in range(n):
        x = bytearray(whole)
        for _ in range(1 + i % 3): p = r.randrange(a, b - 8); x[p:p + 8] = struct.pack('<q', r.choice([0, 1, -1, 7, 1 << 31, 1 << 40, 1 << 62, r.getrandbits(16)]))
        if i % 10 == 9: x = x[:r.randrange(b)]
        open(f'{d}/x', 'wb').write(x); cmd = [prog, 'pack', f'{d}/y', f'{d}/x'] if head else [prog, 'eval', f'{d}/x', '--ids', ids, '--gen', '1', '--ram', '1', '--ctx', '1024', '--threads', '2']
        t = time.time()
        try: q = subprocess.run(cmd, capture_output=True, timeout=10); k = {0: 'accepted', 1: 'message'}.get(q.returncode) or ('crash ' + signal.Signals(-q.returncode).name if q.returncode < 0 else f'exit {q.returncode}')
        except subprocess.TimeoutExpired: k = 'hang'
        if k == 'message' and (b'bad_alloc' in q.stderr or b'vector' in q.stderr or b'basic_string' in q.stderr or b'map::at' in q.stderr): k = 'message without sense'
        c[k] += 1; total[k] += 1
        if k.startswith('crash') and k not in first: first[k] = 1; open(f'{d}/{f}-{k[6:]}', 'wb').write(x)
    print(f, dict(c), flush=True)
print('all', dict(total)); os.remove(f'{d}/x')
