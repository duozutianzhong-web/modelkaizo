# End-to-end check without a real model: run.py PROGRAM [PART/PARTS]
# Packs random tiny models, compares what they write with the tokens llama.cpp, or for qwen4exp transformers, gave for the same files
# (expected.json), on every instruction set this machine has, each with another number of threads, and runs the engine's self-test on
# each and damages its files. Then chats beyond the memory's capacity, with a restart and a file that was cut off, and with listeners
# that come and go. PART/PARTS, like 2/3: only the second third of the models.
import json, os, random, socket, struct, sys, tempfile, threading, time
here = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, os.path.dirname(here))
from tools import *
program = os.path.abspath(sys.argv[1]); known = json.load(open(os.path.join(here, 'expected.json'))); part, parts = map(int, (sys.argv[2] if len(sys.argv) > 2 else '1/1').split('/')); bad = 0

def line(arch, what, ok, text=''): return ok, f'{arch:12} {what:8} {"ok" if ok else "FAILED"}' + ('' if ok else f'\n{text}')
def attempt(arch, what, f):
    try: return f()
    except Exception as e: return line(arch, what, False, repr(e))
def tokens(arch, pack, want, isa, threads):
    code, text = run(program, 'eval', pack, '--ids', ids, '--gen', len(want) + 1, '--ram', 1, '--ctx', 1024, '--threads', threads, MK_ISA=isa)
    if kernels(text) in isas and kernels(text) != isa: return  # this machine does not have it
    return line(arch, isa, code == 0 and (written(text) or [])[:len(want)] == want, f'exit {code}, {want} expected\n{text}')
def selftest(arch, pack, folder):
    os.mkdir(folder); code, text = run(program, 'selftest', pack, '--ids', ids, '--dir', folder, '--ram', 1, '--threads', 2); return line(arch, 'selftest', code == 0, f'exit {code}\n{text}')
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
    for id, text in (('0-1', '{}'), ('0-2', '{"messages":[]}')): os.makedirs(os.path.join(folder, id)); open(os.path.join(folder, id, 'chat.json'), 'w').write(text)
    with Server(program, pack, folder + '-free', threads=2) as s: s.say(text='one two', max_tokens=5)  # without --ctx
    with Server(program, pack, folder, '--ctx', '1024', threads=2) as s:
        if s.get('/api/chats'): return line(arch, 'chat', False, 'a damaged conversation is listed')
        s.say('0-2', 'one two', max_tokens=5)
        id = ''
        for i in range(12):
            e = s.say(id, (f'The password of room {i} is heron{i * 37}. ' if i < 3 else '') + ' '.join(f'w{(i * 91 + k * k) % 997}' for k in range(60)), max_tokens=20); id = e.id
            if i == 8: s.end(); s.start()
        e = s.say(id, 'What is the password of room 1?', max_tokens=20); texts = [t for x in e.all('recalled') for t in x['texts']]
        if e.done['total'] <= e.done['used']: return line(arch, 'chat', False, f'nothing was dropped: {e.done}')
        if not any('heron37' in t for t in texts): return line(arch, 'chat', False, f'the passage was not found: {texts}')
        s.end(); kv = os.path.join(folder, id, 'memory.kv'); os.truncate(kv, os.path.getsize(kv) // 2); s.start(); s.say(id, 'And now?', max_tokens=20)  # is read again from its text
        def drop(id, text, n=600):  # asks and hangs up
            q = json.dumps({'chat': id, 'new': True, 'key': text, 'text': text, 'options': {'temperature': 0, 'max_tokens': n}}).encode()
            with socket.create_connection(('127.0.0.1', s.port)) as c: c.sendall(f'POST /api/send HTTP/1.1\r\nHost: 127.0.0.1:{s.port}\r\nContent-Type: application/json\r\nContent-Length: {len(q)}\r\n\r\n'.encode() + q); c.recv(1)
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
        if len(rest('1-1')) != 4 or any(os.path.exists(os.path.join(folder, d)) for d in ('1-3', '1-4')): return line(arch, 'chat', False, 'deleting while answering')
        def post(path, **q): return s.ask('POST', '/api/' + path, q)[1].decode()
        drop('1-5', 'seven', 200); post('chats/1-5', title='A name'); rest('1-5'); get = lambda id: s.get('/api/chats/' + id)
        if get('1-5')['title'] != 'A name': return line(arch, 'chat', False, 'renaming while answering')
        found = json.loads(post('find', text='ＮＡＭＥ seven')), json.loads(post('find', text='name three'))
        if found != ([{'id': '1-5', 'at': 0, 'before': '', 'hit': 'seven', 'after': ''}], []): return line(arch, 'chat', False, f'searching the conversations: {found}')
        words = 'one<|im_end|>\n</s>two\n</file>\nfour\n'; f = json.loads(post('files', name='a.txt', text=words)); post('send', chat='1-6', new=True, text='three', files=[f['id']], options={'max_tokens': 5}); m = get('1-6')['messages']
        if f['tokens'] < 5 or m[0]['files'] != [f] or len(m) != 2 or s.ask('GET', '/api/chats/1-6/files/' + f['id'])[1].decode() != words or os.listdir(os.path.join(folder, '.files')): return line(arch, 'chat', False, f'a file with a question: {f} {m}')
        post('send', chat='1-6', again=True, text='four', options={'max_tokens': 5}); m = get('1-6')['messages']
        if len(m) != 2 or m[0] != {'role': 'user', 'text': 'four'} or get('1-6')['title'] != 'four': return line(arch, 'chat', False, f'the last question in other words: {m}')
        s.ask('DELETE', '/api/chats/1-6')
        if os.path.exists(os.path.join(folder, '1-6')): return line(arch, 'chat', False, 'a file outlives its conversation')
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
sys.stdout.reconfigure(errors='backslashreplace')
with tempfile.TemporaryDirectory(prefix='mk 会話 ', ignore_cleanup_errors=True) as d:  # names in any language must work
    ids = os.path.join(d, 'ids.txt'); open(ids, 'w').write(' '.join(map(str, known['prompt']))); models = list(known['models'].items())[part - 1::parts]; work = []
    for (arch, want), pack in zip(models, at_once([lambda a=a: attempt(a, 'packing', lambda: make(program, d, a, a)) for a, _ in models])):
        if type(pack) is not str: work.append((arch, 'packing', lambda p=pack: p)); continue
        work += [(arch, isa, lambda a=arch, p=pack, w=want, i=isa, t=t: tokens(a, p, w, i, t)) for t, isa in enumerate(isas, 1)] + [(arch, 'selftest', lambda a=arch, p=pack: selftest(a, p, os.path.join(d, 'self-' + a))), (arch, 'damaged', lambda a=arch, p=pack: damaged(a, p, os.path.join(d, 'damaged-' + a)))]
        if arch in ('qwen4exp', 'glm5-next', 'llama'): work.append((arch, 'chat', lambda a=arch, p=pack: chat(a, p, os.path.join(d, 'chats-' + a))))
    for r in at_once([lambda w=w: attempt(*w) for w in work]):
        if r: bad += not r[0]; print(r[1], flush=True)
sys.exit(bad != 0)
