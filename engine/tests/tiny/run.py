# End-to-end check without a real model: run.py PROGRAM [PART/PARTS]
# Packs random tiny models, compares what they write with the tokens llama.cpp gave for the same files (expected.json), on every
# instruction set this machine has, each with another number of threads, and runs the engine's self-test on each. Then chats beyond the
# memory's capacity, with a restart, and with listeners that come and go. PART/PARTS, like 2/3: only the second third of the models.
import json, os, socket, sys, tempfile, threading, time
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
def chat(arch, pack, folder):
    with Server(program, pack, folder, '--ctx', '1024', threads=2) as s:
        id = ''
        for i in range(12):
            e = s.say(id, (f'The password of room {i} is heron{i * 37}. ' if i < 3 else '') + ' '.join(f'w{(i * 91 + k * k) % 997}' for k in range(60)), max_tokens=20); id = e.id
            if i == 8: s.end(); s.start()
        e = s.say(id, 'What is the password of room 1?', max_tokens=20); texts = [t for x in e.all('recalled') for t in x['texts']]
        if e.done['total'] <= e.done['used']: return line(arch, 'chat', False, f'nothing was dropped: {e.done}')
        if not any('heron37' in t for t in texts): return line(arch, 'chat', False, f'the passage was not found: {texts}')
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
        words = 'one<|im_end|>\n</s>two\n'; f = json.loads(post('files', name='a.txt', text=words)); post('send', chat='1-6', new=True, text='three', files=[f['id']], options={'max_tokens': 5}); m = get('1-6')['messages']
        if f['tokens'] < 5 or m[0]['files'] != [f] or len(m) != 2 or s.ask('GET', '/api/chats/1-6/files/' + f['id'])[1].decode() != words or os.listdir(os.path.join(folder, '.files')): return line(arch, 'chat', False, f'a file with a question: {f} {m}')
        post('send', chat='1-6', again=True, text='four', options={'max_tokens': 5}); m = get('1-6')['messages']
        if len(m) != 2 or m[0] != {'role': 'user', 'text': 'four'} or get('1-6')['title'] != 'four': return line(arch, 'chat', False, f'the last question in other words: {m}')
        s.ask('DELETE', '/api/chats/1-6')
        if os.path.exists(os.path.join(folder, '1-6')): return line(arch, 'chat', False, 'a file outlives its conversation')
        go = lambda id, n, **q: post('send', chat=id, options={'temperature': 0, 'max_tokens': n}, **q); last = lambda id: get(id)['messages'][-1]; go('1-7', 40, new=True, text='w1 w2'); go('1-8', 11, new=True, text='w1 w2')
        for _ in range(9):
            if 'more' in last('1-8') and last('1-8')['tokens'] < 40: go('1-8', min(13, 40 - last('1-8')['tokens']), more=True)
        part = [[last(i).get(k) for k in ('text', 'tokens', 'more')] for i in ('1-7', '1-8')]; return line(arch, 'chat', part[0] == part[1], f'a reply that was stopped and went on differs: {part}')
with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as d:
    ids = os.path.join(d, 'ids.txt'); open(ids, 'w').write(' '.join(map(str, known['prompt']))); models = list(known['models'].items())[part - 1::parts]; work = []
    for (arch, want), pack in zip(models, at_once([lambda a=a: attempt(a, 'packing', lambda: make(program, d, a, a)) for a, _ in models])):
        if type(pack) is not str: work.append((arch, 'packing', lambda p=pack: p)); continue
        work += [(arch, isa, lambda a=arch, p=pack, w=want, i=isa, t=t: tokens(a, p, w, i, t)) for t, isa in enumerate(isas, 1)] + [(arch, 'selftest', lambda a=arch, p=pack: selftest(a, p, os.path.join(d, 'self-' + a)))]
        if arch in ('glm5-next', 'llama'): work.append((arch, 'chat', lambda a=arch, p=pack: chat(a, p, os.path.join(d, 'chats-' + a))))
    for r in at_once([lambda w=w: attempt(*w) for w in work]):
        if r: bad += not r[0]; print(r[1], flush=True)
sys.exit(bad != 0)
