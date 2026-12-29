# For a while only: the chat of cards.py again and again, until an answer breaks off. often.py PROGRAM TIMES AT_ONCE
import collections, concurrent.futures, os, re, shutil, subprocess, sys, tempfile, time
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')); from tools import *
program = os.path.abspath(sys.argv[1]); seen = collections.Counter(); here = os.path.dirname(os.path.abspath(__file__)); shown = 0
def errors(): return subprocess.run(['powershell', '-Command', "Get-WinEvent -FilterHashtable @{LogName='Application'; ProviderName='Application Error','Windows Error Reporting'} -MaxEvents 3 | Format-List TimeCreated,Message"], capture_output=True, text=True, errors='replace').stdout
def place(offset):  # the function in the /MAP file
    best = None
    for l in open(os.path.splitext(program)[0] + '.map', errors='replace'):
        m = re.match(r'\s*[0-9a-f]{4}:[0-9a-f]{8}\s+(\S+)\s+([0-9a-f]{16})', l)
        if m and int(m[2], 16) - 0x140000000 <= offset and (not best or int(m[2], 16) > best[0]): best = int(m[2], 16), m[1]
    return best
with tempfile.TemporaryDirectory(prefix='mk GPU 無し ', ignore_cleanup_errors=True) as d:
    pack = make(program, d, 'tiny', 'llama')
    if os.name == 'nt':
        there = os.path.join(os.environ['SystemRoot'], 'System32', 'vulkan-1.dll'); print('driver there', os.path.exists(there))
        subprocess.run(['clang-cl', '/nologo', '/LD', '/MT', os.path.join(here, 'no_card.cpp'), '/Fe:vulkan-1.dll'], cwd=d, check=True, capture_output=True); shutil.copy(os.path.join(d, 'vulkan-1.dll'), there)
    t0 = time.time()
    def one(i):
        global shown
        how = ('none', 'refuses', 'old')[i % 3]; folder = os.path.join(d, str(i))
        with Server(program, pack, folder, env={'NO_CARD': how}) as s:
            e = []; t = time.time(); why = ''
            try:
                for x in s.events(text='one'): e.append(x)
            except Exception as x: why = f'{type(x).__name__} {x}'
            took = time.time() - t
            if e and e[-1]['type'] == 'done': seen[f'whole, {e[-1].get("tokens")} tokens{", slow" if any(x["type"] == "speed" for x in e) else ""}'] += 1; return
            try: s.p.wait(20)
            except subprocess.TimeoutExpired: pass
            code = s.p.poll(); seen[f'broken off, {"alive" if code is None else hex(code & 0xffffffff)}'] += 1
            if shown < 5:
                shown += 1; print(f'== {i} {how}: after {took:.2f} s {why} last {e[-1:]} text {sum(len(x.get("delta", "")) for x in e)}, exit {code}, says {s.words()[-500:]}, files {tree(folder)}', flush=True)
                if code is None:
                    try: k = s.get('/api/chats/' + e[0]['id'])['messages'][-1]; print('   kept', {a: b for a, b in k.items() if a != 'text'}, len(k.get('text', '')), 'status', s.get('/api/status').get('busy'))
                    except Exception as x: print('   asked again:', x)
                elif os.name == 'nt':
                    time.sleep(3); w = errors(); print(w[:2500]); o = re.search(r'[Ff]ault offset: 0x([0-9a-f]+)', w); print('   in', o and place(int(o[1], 16)))
    with concurrent.futures.ThreadPoolExecutor(int(sys.argv[3])) as x:
        for n, f in enumerate(concurrent.futures.as_completed([x.submit(one, i) for i in range(int(sys.argv[2]))])):
            if f.exception(): seen[f'{f.exception()!r}'[:200]] += 1
            if n % 100 == 99: print(dict(seen), round(time.time() - t0), 's', flush=True)
    print(dict(seen), round(time.time() - t0), 's')
