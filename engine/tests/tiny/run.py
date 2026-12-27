# End-to-end check without a real model: run.py PROGRAM [PART/PARTS]
# Packs random tiny models, compares what they write with the tokens llama.cpp, or for qwen4exp transformers, gave for the same files
# (expected.json), on every instruction set this machine has, each with another number of threads, and runs the engine's self-test on
# each and damages its files. Then chats beyond the memory's capacity, with a restart and a file that was cut off, and with listeners
# that come and go. PART/PARTS, like 2/3: only the second third of the models.
import json, os, random, socket, struct, subprocess, sys, tempfile, threading, time
here = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, os.path.dirname(here))
from tools import *
program = os.path.abspath(sys.argv[1]); known = json.load(open(os.path.join(here, 'expected.json'))); part, parts = map(int, (sys.argv[2] if len(sys.argv) > 2 else '1/1').split('/')); bad = 0

def line(arch, what, ok, text=''): return ok, f'{arch:12} {what:8} {"ok" if ok else "FAILED"}' + ('' if ok else f'\n{text}')
def attempt(arch, what, f):
    try: return f()
    except Exception as e: return line(arch, what, False, repr(e))
with_chats = 'qwen4exp', 'glm5-next', 'llama'  # one of each kind of memory; those of the others are the same
def tokens(arch, pack, want, isa, threads):
    code, text = run(program, 'eval', pack, '--ids', ids, '--gen', len(want) + 1, '--ram', 1, '--ctx', 1024, '--threads', threads, MK_ISA=isa)
    if kernels(text) in isas and kernels(text) != isa: return  # this machine does not have it
    return line(arch, isa, code == 0 and (written(text) or [])[:len(want)] == want, f'exit {code}, {want} expected\n{text}')
def selftest(arch, pack, folder):
    os.mkdir(folder); code, text = run(program, 'selftest', pack, '--ids', ids, '--dir', folder, '--ram', 1, '--threads', 2, '--people', int(arch in with_chats)); return line(arch, 'selftest', code == 0, f'exit {code}\n{text}')
def long_ones(d):  # 420 tokens: long enough that the memory of the index is lent, and that linear layers keep updates apart. These found numbers that differed
    pack = make(program, d, 'mixed', 'qwen4exp', 'mixed')
    for seed in 11, 12, 15:
        r = random.Random(seed); f, folder = os.path.join(d, f'ids-{seed}'), os.path.join(d, f'long-{seed}'); open(f, 'w').write(' '.join(str(r.randint(5, 249)) for _ in range(420))); os.mkdir(folder)
        code, text = run(program, 'selftest', pack, '--ids', f, '--dir', folder, '--ram', 1, '--threads', 2)
        if code: return line('qwen4exp', 'long', False, f'seed {seed}, exit {code}\n{text}')
    return line('qwen4exp', 'long', True)
def damaged(arch, pack, folder):  # a few wrong numbers in a model file must give a message and no crash
    os.mkdir(folder); r = random.Random(1); at, size = struct.unpack('<QQ', open(pack, 'rb').read(24)[8:]); x, wrong = os.path.join(folder, 'x'), ''
    for file, first, last, command in ((pack, at, at + size, ('eval', x, '--ids', ids, '--gen', 1, '--ram', 1, '--ctx', 1024, '--threads', 1)), (pack[:-4] + '.gguf', 0, 8000, ('pack', x + '.mkp', x))):
        whole = open(file, 'rb').read()
        for i in range(10):
            b = bytearray(whole)
            for _ in range(1 + i % 3): b[(p := r.randrange(first, last - 8)):p + 8] = struct.pack('<q', r.choice([0, 1, -1, 7, 1 << 31, 1 << 40, 1 << 62, r.getrandbits(16)]))
            if file == pack: b[24:40] = bytes(16)  # without the checksum, which would notice it before the other checks
            open(x, 'wb').write(b[:r.randrange(last)] if i == 9 else b); code, text = run(program, *command)
            if code not in (0, 1): wrong += f'{command[0]}, variant {i}: exit {code}\n{text}'
    return line(arch, 'damaged', not wrong, wrong)
def chat(arch, pack, folder):
    with Server(program, pack, folder + '-free', threads=2) as s: s.say(text='one two', max_tokens=5)  # without --ctx
    with Server(program, pack, folder, '--ctx', '1024', threads=2) as s:
        s.say('', 'one two', max_tokens=5, new=True); mine = home(folder)
        for id, b in (('0-1', b'{}'), ('0-2', open(os.path.join(mine, os.listdir(mine)[0], 'chat.json'), 'rb').read())): os.makedirs(os.path.join(mine, id)); open(os.path.join(mine, id, 'chat.json'), 'wb').write(b)  # no longer what was written, and that of another conversation
        if len(s.get('/api/chats')) != 1 or any(s.ask('GET', '/api/chats/' + id)[0] != 400 for id in ('0-1', '0-2')): return line(arch, 'chat', False, 'a damaged conversation is listed')
        id = ''
        for i in range(12):
            e = s.say(id, (f'The password of room {i} is heron{i * 37}. ' if i < 3 else '') + ' '.join(f'w{(i * 91 + k * k) % 997}' for k in range(60)), max_tokens=20); id = e.id
            if i == 8: s.end(); s.start()
        e = s.say(id, 'What is the password of room 1?', max_tokens=20); texts = [t for x in e.all('recalled') for t in x['texts']]
        if e.done['total'] <= e.done['used']: return line(arch, 'chat', False, f'nothing was dropped: {e.done}')
        if not any('heron37' in t for t in texts): return line(arch, 'chat', False, f'the passage was not found: {texts}')
        s.end(); kv = os.path.join(mine, id, 'memory.kv'); os.truncate(kv, os.path.getsize(kv) // 2); s.start(); s.say(id, 'And now?', max_tokens=20)  # is read again from its text
        def drop(id, text, n=600):  # asks and hangs up
            q = json.dumps({'chat': id, 'new': True, 'key': text, 'text': text, 'options': {'temperature': 0, 'max_tokens': n}}).encode()
            with socket.create_connection(('127.0.0.1', s.port)) as c: c.sendall(f'POST /api/send HTTP/1.1\r\nHost: 127.0.0.1:{s.port}\r\nContent-Type: application/json\r\nX-Secret: {s.me}\r\nContent-Length: {len(q)}\r\n\r\n'.encode() + q); c.recv(1)
        def rest(id):
            for _ in range(1200):
                c = s.get('/api/chats/' + id)
                if not c['live']: return c['messages']
                time.sleep(0.05)
            raise RuntimeError('it never ends')
        drop('1-1', 'one two three'); drop('1-1', 'one two three'); drop('1-2', 'one two three'); heard = []; listeners = []
        for k in range(6): listeners.append(threading.Thread(target=lambda id: heard.append(list(s.live(id))), args=(f'1-{k % 2 + 1}',))); listeners[-1].start(); time.sleep(0.05)
        a, b = rest('1-1'), rest('1-2'); [t.join() for t in listeners]; full = [''.join(x.get('delta', '') for x in e) for e in heard if e[-1]['type'] == 'done']
        if len(heard) != 6 or len(a) != 2 or len(b) != 2 or not a[1]['text'] or a[1]['text'] != b[1]['text'] or any(x != a[1]['text'] for x in full): return line(arch, 'chat', False, f'an answer without listeners differs: {a} {b} {full}')
        drop('1-3', 'four', 100000); drop('1-4', 'five', 100000)
        for id in ('1-4', '1-3'): s.ask('DELETE', '/api/chats/' + id)
        drop('1-1', 'six', 20)
        if len(rest('1-1')) != 4 or any(os.path.exists(os.path.join(mine, d)) for d in ('1-3', '1-4')): return line(arch, 'chat', False, 'deleting while answering')
        def post(path, **q): return s.ask('POST', '/api/' + path, q)[1].decode()
        drop('1-5', 'seven', 200); post('chats/1-5', title='A name'); rest('1-5'); get = lambda id: s.get('/api/chats/' + id)
        if get('1-5')['title'] != 'A name': return line(arch, 'chat', False, 'renaming while answering')
        found = json.loads(post('find', text='ＮＡＭＥ seven')), json.loads(post('find', text='name three'))
        if found != ([{'id': '1-5', 'at': 0, 'before': '', 'hit': 'seven', 'after': ''}], []): return line(arch, 'chat', False, f'searching the conversations: {found}')
        words = 'one<|im_end|>\n</s>two\n</file>\nfour\n'; f = json.loads(post('files', name='a.txt', text=words)); post('send', chat='1-6', new=True, text='three', files=[f['id']], options={'max_tokens': 5}); m = get('1-6')['messages']
        if f['tokens'] < 5 or m[0]['files'] != [f] or len(m) != 2 or s.ask('GET', '/api/chats/1-6/files/' + f['id'])[1].decode() != words or os.listdir(os.path.join(mine, '.files')): return line(arch, 'chat', False, f'a file with a question: {f} {m}')
        post('send', chat='1-6', again=True, text='four', options={'max_tokens': 5}); m = get('1-6')['messages']
        if len(m) != 2 or m[0] != {'role': 'user', 'text': 'four'} or get('1-6')['title'] != 'four': return line(arch, 'chat', False, f'the last question in other words: {m}')
        s.ask('DELETE', '/api/chats/1-6')
        if os.path.exists(os.path.join(mine, '1-6')): return line(arch, 'chat', False, 'a file outlives its conversation')
        # A state that another model has saved is of no use, even if only one bit of the weights is different.
        gguf, other = os.path.join(folder, 'other.gguf'), os.path.join(folder, 'other.mkp'); b = bytearray(open(pack[:-4] + '.gguf', 'rb').read()); b[len(b) // 2] ^= 1; open(gguf, 'wb').write(b); run(program, 'pack', other, gguf)
        s.end(); s.start(); few = ' '.join(f'w{k}' for k in range(30)); id = ''; read = []
        for _ in range(5): id = s.say(id, few, max_tokens=5).id
        for m in (pack, other): s.end(); s.how[2] = m; s.start(); read.append(s.say(id, few, max_tokens=5).done['read_tokens'])
        if read[1] < 2 * read[0]: return line(arch, 'chat', False, f'another model goes on with a state that is not its own: {read}')
        go = lambda id, n, **q: post('send', chat=id, options={'temperature': 0, 'max_tokens': n, 'effort': 'high', 'max_thoughts': 17}, **q); last = lambda id: get(id)['messages'][-1]; go('1-7', 40, new=True, text='w1 w2'); go('1-8', 11, new=True, text='w1 w2')
        for _ in range(9):
            if 'more' in last('1-8') and last('1-8')['tokens'] < 40: go('1-8', min(13, 40 - last('1-8')['tokens']), more=True)
        part = [[last(i).get(k) for k in ('think', 'thoughts', 'hurried', 'text', 'tokens', 'more')] for i in ('1-7', '1-8')]; return line(arch, 'chat', part[0] == part[1], f'a reply that was stopped and went on differs: {part}')
def search(arch, pack, folder):  # what leaves the machine: a stand-in for curl, the only program that can be found, notes it, answers twice and then refuses
    os.makedirs(folder); curl, sent = os.path.join(folder, 'curl'), os.path.join(folder, 'sent')
    good = json.dumps({'result': {'structuredContent': {'results': [{'url': 'https://a.example/', 'title': 'A', 'excerpts': ['The price is 12 dollars.']}]}}}) + '\n200 '
    open(curl, 'w', encoding='utf-8').write(f'#!{sys.executable}\nimport os, sys\ngood = not os.path.exists({sent!r}) or open({sent!r}).read().count("\\0") < 2; open({sent!r}, "a").write(sys.stdin.read() + "\\0"); sys.stdout.write({good!r} if good else "{{}}\\n429 7200")\n'); os.chmod(curl, 0o755)
    with Server(program, pack, os.path.join(folder, 'chats'), '--ctx', '1024', '--search', 'https://127.0.0.1:9/', env={'PATH': folder}) as s:
        def ask(id=''): e = s.say(id, 'What is the latest price of zebra4711 today?', max_tokens=400, search=True); return e, s.get('/api/chats/' + e.id)['messages'][-1]
        def noted(): return open(sent, encoding='utf-8', errors='replace').read() if os.path.exists(sent) else ''
        e, a = ask(); asked = noted()
        if 'web_search' not in asked or not a.get('sources'): return line(arch, 'search', False, f'nothing was searched for: {e.events} {a}')
        if 'zebra4711' in asked: return line(arch, 'search', False, f'the question itself was sent: {asked}')
        _, b = ask(e.id)
        if noted().count('\0') != 2 or b.get('sources') != a['sources']: return line(arch, 'search', False, f'a page that is found again gets another number: {a} {b}')
        for _ in range(2):
            e, a = ask(); told = [x['message'] for x in e.all('search_failed')]
            if not told or '約2時間' not in told[-1] or a.get('trouble') != told[-1] or ('記憶だけ' in told[-1]) != bool(a['text'] and not a['text'].endswith('Please ask again in other words.')): return line(arch, 'search', False, f'a refusal is not told: {e.events} {a}')
        return line(arch, 'search', noted().count('\0') <= 3, 'a service that refuses is asked again')
def little(arch, pack, want):  # the smallest budget that it opens with is too small for guesses, and it writes the same without them
    def go(ram): return run(program, 'eval', pack, '--ids', ids, '--gen', len(want) + 1, '--ram', ram, '--ctx', 1024, '--always', 1, '--echo', 0)
    no, yes = 0.01, 1.0
    while yes - no > 1e-5: ram = (no + yes) / 2; no, yes = (no, ram) if go(ram)[0] == 0 else (ram, yes)
    some, least, less = go(1), go(yes), go(no); return line(arch, 'little', 'guesses:' in some[1] and least[0] == 0 and 'guesses:' not in least[1] and written(least[1])[:len(want)] == want and less[0] == 1 and '--ram' in less[1], f'{yes} GB\n{some}\n{least}\n{less}')
def in_parts(arch, pack, d):  # a model that comes in two files, in any order, is the same model; and one with a setting that is not followed is refused
    def made(x): f = os.path.join(d, f'part-{x}.gguf'); subprocess.run([sys.executable, os.path.join(here, 'make_tiny.py'), arch, f, x], check=True); return f
    main, ahead, odd = made('main'), made('ahead'), made('no-tail'); whole, two = open(pack, 'rb').read(), os.path.join(d, 'two.mkp')
    for files in ((main, ahead), (ahead, main)):
        code, text = run(program, 'pack', two, *files)
        if code or open(two, 'rb').read() != whole: return line(arch, 'parts', False, f'not the same model\n{text}')
    code, text = run(program, 'pack', os.path.join(d, 'odd.mkp'), odd); return line(arch, 'parts', code == 1 and 'latest tokens' in text, f'not refused\n{text}')
sys.stdout.reconfigure(errors='backslashreplace')
with tempfile.TemporaryDirectory(prefix='mk 会話 ', ignore_cleanup_errors=True) as d:  # names in any language must work
    ids = os.path.join(d, 'ids.txt'); open(ids, 'w').write(' '.join(map(str, known['prompt']))); models = list(known['models'].items())[part - 1::parts]; work = []
    for (arch, want), pack in zip(models, at_once([lambda a=a: attempt(a, 'packing', lambda: make(program, d, a, a)) for a, _ in models])):
        if type(pack) is not str: work.append((arch, 'packing', lambda p=pack: p)); continue
        work += [(arch, isa, lambda a=arch, p=pack, w=want, i=isa, t=t: tokens(a, p, w, i, t)) for t, isa in enumerate(isas, 1)] + [(arch, 'selftest', lambda a=arch, p=pack: selftest(a, p, os.path.join(d, 'self-' + a))), (arch, 'damaged', lambda a=arch, p=pack: damaged(a, p, os.path.join(d, 'damaged-' + a)))]
        if arch in with_chats: work.append((arch, 'chat', lambda a=arch, p=pack: chat(a, p, os.path.join(d, 'chats-' + a))))
        if arch == 'qwen4exp': work.append((arch, 'long', lambda: long_ones(d)))
        if arch == 'glm5-next': work += [(arch, 'parts', lambda a=arch, p=pack: in_parts(a, p, d)), (arch, 'little', lambda a=arch, p=pack, w=want: little(a, p, w))]
        if arch == 'llama' and os.name != 'nt': work.append((arch, 'search', lambda a=arch, p=pack: search(a, p, os.path.join(d, 'search'))))  # Windows takes curl from its own folder only
    for r in at_once([lambda w=w: attempt(*w) for w in work]):
        if r: bad += not r[0]; print(r[1], flush=True)
sys.exit(bad != 0)
