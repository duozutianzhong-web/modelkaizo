# The server from outside: conversations, stopping, retrying, deleting, coming back after a crash, and requests that are broken or come from somewhere else.
# server.py PROGRAM
import base64, http.client, os, re, socket, subprocess, sys, tempfile, threading, time
from tools import *
program = os.path.abspath(sys.argv[1]); check = Checks()
ANSWER = 'はい、どうぞ。\n'; SCRIPT = json.dumps({'</think>': ANSWER, ANSWER: '<|im_end|>', '<think>': 'tick ', 'tick ': 'tick '})  # thinks without end, or answers at once

def idle(s, within=10):  # how long until nothing is being written any more
    t = time.time()
    while s.get('/api/status')['busy']:
        if time.time() - t > within: raise RuntimeError('still busy')
        time.sleep(0.02)
    return time.time() - t
def thinking(s, id=''):  # begins an answer that does not end; returns once it is under way
    e = s.events(id, 'x', effort='high', max_tokens=1e6); head = next(e); assert head['type'] == 'chat', head
    thought = ''
    while not thought.startswith('tick tick'): thought += next(x['delta'] for x in e if x['type'] == 'think')
    return head['id'], e

def requests(pack, d):
    with Server(program, pack, d) as s:
        here_, there = f'127.0.0.1:{s.port}', 'http://evil.example'; id = s.say(text='短く').id; path = '/api/chats/' + id
        page = lambda name: open(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'web', name), 'rb').read(); check(s.ask('GET', '/') == (200, page('index.html')) and s.ask('GET', '/index.html?x')[1] == page('index.html') and s.ask('GET', '/monitor')[1] == page('monitor.html'), 'the pages are delivered as they are')
        r = s.get('/api/status'); check({'version', 'busy', 'preparing', 'answering', 'waiting', 'model', 'thinking', 'search', 'capacity', 'ram', 'kernels', 'threads'} <= set(r) and not r['busy'], 'status', r)
        r = [s.get(p) for p in ('/api/load', '/api/load/5', '/api/load/-5', '/api/load/x')]; check(all({'run', 'every', 'cpu', 'ram'} <= set(x) for x in r), 'load', r[0])
        check(s.ask('GET', '/api/nothing')[0] == s.ask('PUT', path, {})[0] == s.ask('POST', '/api/chats', {})[0] == 404, 'unknown addresses')
        # Pages of other sites that are open in the same browser.
        for what, head in {'a foreign origin': {'Origin': there}, 'an origin on another port': {'Origin': 'http://127.0.0.1:1'}, 'a hidden origin': {'Origin': 'null'}, 'https': {'Origin': 'https://' + here_}, 'a foreign host name': {'Host': f'evil.example:{s.port}'}, 'no port in the host name': {'Host': '127.0.0.1'}}.items():
            got = [s.ask(m, p, b, head)[0] for m, p, b in (('GET', '/', None), ('GET', '/api/status', None), ('GET', '/api/load', None), ('GET', '/api/chats', None), ('GET', path, None), ('GET', path + '/live', None), ('POST', '/api/send', {'text': 'x'}), ('POST', '/api/stop', {}), ('DELETE', path, None), ('OPTIONS', '/api/send', None))]; check(set(got) == {403}, what + ' is refused', got)
        check(s.ask('GET', path, None, {'Origin': 'http://' + here_})[0] == s.ask('GET', path, None, {'Host': f'localhost:{s.port}', 'Origin': f'http://localhost:{s.port}'})[0] == 200, 'the own page is not')
        check(s.ask('POST', '/api/send', {'text': 'x'}, {'Content-Type': 'text/plain'})[0] == 400, 'a form of another site cannot send')
        check([x['id'] for x in s.get('/api/chats')] == [id], 'none of them has left anything')
        # Names of conversations are not paths.
        open(os.path.join(d, 'keep'), 'w').close(); got = [s.ask(m, '/api/chats/' + x)[0] for x in ('', '..', '../keep', '..%2Fkeep', '/etc/passwd', 'KEEP', 'a' * 41, '.need.json', '1-1') for m in ('GET',)] + [s.ask('DELETE', '/api/chats/' + x)[0] for x in ('', '..', '../keep', '.need.json')]
        check(set(got) == {400} and os.path.exists(os.path.join(d, 'keep')), 'odd names of conversations', got); check([x['type'] for x in s.live('../keep')] == ['none'], 'nor is anything to be heard of them')
        for what, body in {'nothing': b'', 'half an object': b'{"text": "a', 'text behind it': b'{"text": "a"} x', 'a list': b'[1]', 'no text': b'{}', 'a number as text': b'{"text": 5}', 'a thousand lists': b'[' * 1000, 'wrong escape': b'{"text": "\\u12"}'}.items(): check(s.ask('POST', '/api/send', body)[0] == 400, 'broken: ' + what)
        check(s.ask('POST', '/api/send', {'chat': '1-1', 'text': 'x'})[0] == s.ask('POST', '/api/send', {'chat': '../x', 'new': True, 'text': 'x'})[0] == s.ask('POST', '/api/send', {'again': True})[0] == 400 and len(s.get('/api/chats')) == 1, 'an unknown conversation cannot be continued, an empty one not be retried'); check([x['type'] for x in s.live(id)] == ['none'], 'nothing to listen to')
        def raw(data, close=True):  # what comes back until the server hangs up
            with socket.create_connection(('127.0.0.1', s.port), 10) as c:
                try:
                    c.sendall(data); close and c.shutdown(socket.SHUT_WR); r = b''
                    while b := c.recv(65536): r += b
                    return r
                except ConnectionError: return b''
        host = f'Host: {here_}\r\n'.encode()
        for what, data in {'nothing': b'', 'an empty line': b'\r\n\r\n', 'one word': b'GET\r\n' + host + b'\r\n', 'half a request': b'GET / HTTP/1.1\r\nHo', 'a body that is cut off': b'POST /api/send HTTP/1.1\r\n' + host + b'Content-Type: application/json\r\nContent-Length: 99\r\n\r\n{"text"',
            'a huge body': b'POST /api/send HTTP/1.1\r\n' + host + b'Content-Type: application/json\r\nContent-Length: 99999999999999\r\n\r\n{}', 'a negative length': b'POST /api/stop HTTP/1.1\r\n' + host + b'Content-Type: application/json\r\nContent-Length: -5\r\n\r\n{}', 'an endless head': b'GET / HTTP/1.1\r\n' + b'X: ' + b'x' * 300000}.items():
            r = raw(data, close=what != 'an endless head'); check(not r, 'broken: ' + what, r[:200])
        check(all(raw(x + b'\r\n\r\n').startswith(b'HTTP/1.1 403 ') for x in (b'GET / HTTP/1.1', bytes(range(256)) * 9)), 'a request without a host name, and noise')
        with socket.create_connection(('127.0.0.1', s.port)) as silent, socket.create_connection(('127.0.0.1', s.port)) as slow:
            for b in b'GET /api/status HTTP/1.1\r\n' + host + b'\r\n': slow.sendall(bytes([b]))
            check(slow.recv(100).startswith(b'HTTP/1.1 200 '), 'a request that comes letter by letter, while another client says nothing')
        r = subprocess.run(s.how, capture_output=True, timeout=60); check(r.returncode == 1 and str(s.port).encode() in r.stderr, 'a second one on the same port says why it cannot start', r)
        check(s.p.poll() is None and s.say(id, 'noch einmal').text == ANSWER, 'and it still answers')

def control(pack, d):
    with Server(program, pack, d) as s:
        odd = '漢字 😀 "q" \\ \t<b>&amp;</b>\n<|im_end|>\x01 ' + 'あ' * 50; a = s.say(text=odd); c = s.get('/api/chats/' + a.id); m = c['messages']
        check(a.text == ANSWER and not a.done['stopped'] and m[0]['text'] == odd and m[1]['text'] == ANSWER and 'stopped' not in m[1], 'question and answer are kept as they were', c); check(c['title'] and re.sub(r'[\x00-\x1f]', ' ', odd).startswith(c['title']), 'the title', c['title'])
        t = s.say(text='x', effort='low', max_tokens=7); check(t.thought == 'tick ' * 7 and t.text == '' and t.done['stopped'] and t.done['tokens'] == 7, 'ends at the number of tokens allowed', t.events[-1])
        id, e = thinking(s); r = s.get('/api/status'); check(r['busy'] and r['answering'] == id and s.get('/api/chats/' + id)['live'], 'says that it is busy', r); check(s.ask('POST', '/api/send', {'chat': id, 'text': 'x'})[0] == 400, 'one answer at a time in a conversation')
        w = s.events(text='x'); other = next(w)['id']; got = next(w); check(got['type'] == 'waiting' and got['before'] == 1 and s.get('/api/status')['waiting'] == [other], 'another one waits', got)
        u = s.events(text='y'); third = next(u)['id']; s.stop(third); check(list(u)[-1]['type'] == 'withdrawn' and s.ask('GET', '/api/chats/' + third)[0] == 400, 'a question that waits can be withdrawn')
        t = time.time(); s.stop(id); last = list(e)[-1]; check(last['type'] == 'done' and last['stopped'] and time.time() - t < 5, 'stops at once', last); got = Answer([{'type': 'chat', 'id': other}, *w]); check(got.text == ANSWER and not got.done['stopped'], 'then it is the turn of the other one', got.events[-1])
        m = s.get('/api/chats/' + id)['messages']; check(m[-1]['stopped'] and m[-1]['think'].startswith('tick tick') and m[-1]['tokens'] == last['tokens'], 'what was written before stopping is kept', [m, last]); check(s.say(id, 'weiter').text == ANSWER, 'goes on after stopping')
        s.stop(); s.stop(id); check(s.say(id, 'noch einmal').text == ANSWER, 'stopping while nothing is written does no harm')
        id, e = thinking(s); e.close(); time.sleep(0.3); one, two = s.live(id), s.live(id); got = [next(x for x in l if x['type'] == 'think')['delta'] for l in (one, two)]; check(s.get('/api/status')['answering'] == id and all(x.startswith('tick tick') for x in got), 'goes on when nobody listens, and anyone can listen again from the beginning', got)
        s.stop(id); got = [''.join(x.get('delta', '') for x in l) for l in (one, two)]; idle(s); check(s.get('/api/chats/' + id)['messages'][-1]['stopped'], 'and it can still be stopped')
        id, e = thinking(s); check(s.ask('DELETE', '/api/chats/' + id)[0] == 200 and list(e)[-1]['type'] == 'deleted', 'a conversation can be deleted while an answer is written'); idle(s); check(not os.path.exists(os.path.join(d, id)), 'and its files are gone')
        a = s.say(text='x', key='k1'); n = len(s.get('/api/chats/' + a.id)['messages']); e = list(s.events(a.id, 'x', key='k1')); check([x['type'] for x in e] == ['none'] and len(s.get('/api/chats/' + a.id)['messages']) == n == 2, 'a question that arrives twice is asked once', e)
        id, e = thinking(s); s.end(); s.start(); m = s.get('/api/chats/' + id)['messages']; check([x['role'] for x in m] == ['user'] and s.say(id, 'noch da?').text == ANSWER, 'goes on after a crash in the middle of an answer', m)
        n = len(s.get('/api/chats')); ok = s.ask('DELETE', '/api/chats/' + id)[0] == 200; check(ok and len(s.get('/api/chats')) == n - 1 and s.ask('GET', '/api/chats/' + id)[0] == 400 and not os.path.exists(os.path.join(d, id)), 'a deleted conversation is gone'); check(s.say(text='x').text == ANSWER, 'and a new one can begin')

def renewed(pack, d):  # a deleted conversation is still being answered when a new one of the same name begins
    with Server(program, pack, d) as s:
        def send(method, path, body=b''): c = socket.create_connection(('127.0.0.1', s.port)); c.sendall(f'{method} {path} HTTP/1.1\r\nHost: 127.0.0.1:{s.port}\r\nContent-Type: application/json\r\nContent-Length: {len(body)}\r\n\r\n'.encode() + body); return c
        ask = lambda id, text: send('POST', '/api/send', json.dumps({'chat': id, 'new': True, 'text': text, 'options': {'effort': 'high', 'max_tokens': 1e6}}).encode())
        def until(f):
            t = time.time()
            while not f(s.get('/api/status')):
                if time.time() - t > 20: raise RuntimeError('nothing happens')
                time.sleep(0.01)
        tried = 0; lost = []
        for i in range(20):
            x, y = f'1-{i}', f'2-{i}'; open_ = [ask(x, 'old')]; until(lambda r: r['answering'] == x); open_.append(ask(y, 'other')); until(lambda r: r['waiting'] == [y])
            open_ += [send('DELETE', '/api/chats/' + x), ask(x, 'new')]; until(lambda r: r['answering'] == y); time.sleep(0.1)
            if x in s.get('/api/status')['waiting']:  # else the question was first, and was refused
                tried += 1; code, text = s.ask('GET', '/api/chats/' + x); code == 200 and [m['text'] for m in json.loads(text)['messages']] == ['new'] or lost.append(text)
                if s.ask('POST', '/api/send', {'chat': x, 'new': True, 'text': 'x'})[0] != 400 or s.stop(x)[0] != 200 or s.ask('GET', '/api/chats/' + x)[0] != 400: lost.append('stopping it')
            for c in open_: c.close()
            for z in (y, x): s.stop(z)
            idle(s)
        check(tried > 3 and not lost, 'a new conversation is not deleted with the one that had its name', [tried, lost]); check(s.say('1-0', 'x', new=True).text == ANSWER and s.p.poll() is None, 'and the server goes on')

def pictures(pack, d):  # as far as that goes with a model that cannot see
    with Server(program, pack, d, '--ctx', '4096') as s:
        def add(w=64, h=32, n=None, view='data:image/jpeg;base64,AAAA', rgb=None): return s.ask('POST', '/api/files', {'kind': 'image', 'name': 'a.png', 'size': 9, 'width': w, 'height': h, 'rgb': rgb or base64.b64encode(bytes(w * h * 3 if n is None else n)).decode(), 'view': view})
        code, text = add(); f = json.loads(text); check(code == 200 and f['tokens'] == 0 and f['width'] == 64 and not s.get('/api/status')['images'], 'a picture is taken, but not seen', text)
        bad = [add(n=100), add(w=0), add(w=1.5, n=144), add(rgb='%%%'), add(rgb='AAAA'), add(view='http://x/'), add(view='data:image/jpeg;base64,A\nB')]; check([c for c, _ in bad] == [400] * len(bad), 'damaged pictures are refused', bad)
        ask = lambda n: s.ask('POST', '/api/send', {'chat': '', 'text': '?', 'files': [json.loads(add()[1])['id'] for _ in range(n)], 'options': {'max_tokens': 3}}); code, text = ask(9); check(code == 400 and '8枚' in str(text if isinstance(text, str) else text.decode()), 'nine pictures at once are refused', text); check(ask(8)[0] == 200, 'eight are not')
        check(json.loads(s.ask('GET', '/api/files/' + f['id'])[1]) == {'done': 1} and s.ask('GET', '/api/files/1-1')[0] == 400 and s.ask('GET', '/api/files/..%2f1')[0] == 400, 'nothing to prepare without an encoder')
        s.ask('DELETE', '/api/files/' + f['id']); check(s.ask('GET', '/api/files/' + f['id'])[0] == 400, 'a removed picture is gone')

def memory(name, pack, d):  # what is written must not depend on what happened in between
    n = {'max_tokens': 24}; q = ['Erzähl etwas.', 'Und dann?', '続きをお願いします。', 'Why?']
    with Server(program, pack, d, '--ctx', '4096') as s:
        a = s.say(text=q[0], **n); id = a.id; plain = [a.text] + [s.say(id, x, **n).text for x in q[1:]]; check(all(plain) and len(set(plain)) > 1, name + ': answers', plain)
        a = s.say(text=q[0], **n); b = s.say(text='Etwas anderes.', **n); check([a.text] + [s.say(a.id, x, **n).text for x in q[1:]] == plain, name + ': a conversation in between changes nothing')
        ids = [a.id, b.id]; got = []; a = s.say(text=q[0], **n); got.append(a.text)
        for x in q[1:]: s.end(); s.start(); got.append(s.say(a.id, x, **n).text)
        check(got == plain, name + ': starting again changes nothing', [got, plain])
        a = s.say(text=q[0], **n); got = [s.say(a.id, again=True, **n).text]
        for x in q[1:]: one = s.say(a.id, x, **n).text; two = s.say(a.id, again=True, **n).text; three = s.say(a.id, again=True, **n).text; got.append(one if one == two == three else [one, two, three])
        check(got == plain and len(s.get('/api/chats/' + a.id)['messages']) == 8, name + ': retrying gives the same and replaces the answer', [got, plain])
        e = list(s.events(s.say(text='x', max_tokens=3).id, again=True, temperature=1, seed=5, **n)); f = [s.say(text=q[0], temperature=1, seed=x, **n).text for x in (5, 5, 6)]; check(e[-1]['type'] == 'done' and f[0] == f[1] != f[2], name + ': the same random numbers give the same answer', f)
        for x in ('state', 'state.prev'): os.path.exists(p := os.path.join(d, id, x)) and os.remove(p)
        s.end(); s.start(); check(s.say(id, q[0], **n).text != '', name + ': goes on from the text alone')
        for x in ('state', 'state.prev'): open(os.path.join(d, id, x), 'wb').write(b'\0' * 5000)
        s.end(); s.start(); check(s.say(id, q[1], **n).text != '', name + ': goes on when the saved state is damaged')

def early(name, pack, d):  # files that are read before the question is there: nothing the model reads may change
    n = dict(temperature=0, max_tokens=24); text = ' '.join(f'{x}. Zeile {x * 7919 % 1000}' for x in range(70)); ids = iter(range(1, 99))
    with Server(program, pack, d, '--ctx', '8192') as s:
        add = lambda t=text: json.loads(s.ask('POST', '/api/files', {'name': 'a.txt', 'text': t})[1])['id']; inside = lambda id: sorted(os.listdir(os.path.join(d, id))) if os.path.exists(os.path.join(d, id)) else []
        def read(id, files, typed='a', until=1, **o):
            t = time.time()
            while (r := json.loads(s.ask('POST', '/api/early', {'chat': id, 'files': files, 'text': typed, 'options': o})[1])['done']) < until:
                if time.time() - t > 30: raise RuntimeError(f'only {r} is read')
                time.sleep(0.01)
            return r
        def ask(id, files, q='Why?'):
            e = list(s.listen('/api/send', {'chat': id, 'new': True, 'text': q, 'files': files, 'options': n})); return open(os.path.join(d, id, 'tokens'), 'rb').read(), e[-1]['read_tokens'], e[-1]['type']
        new = lambda: f'1-{next(ids)}'; plain = ask(new(), [add()]); two = ask(new(), [add(), add('Etwas anderes. ' * 40)]); check(plain[1] > 500 and plain[2] == 'done', name + ': answers about a file', plain[1:])
        id, f = new(), add(); read(id, [f]); left = inside(id); listed = [x['id'] for x in s.get('/api/chats')]; got = ask(id, [f])
        check(got[0] == plain[0] and got[1] < 40, name + ': reading a file early changes nothing', [got[0] == plain[0], got[1:], plain[1:]]); check(left in (['memory.kv', 'memory.rec'], ['memory.kv']) and id not in listed, name + ': and leaves no token before the question', left)
        id, f = new(), add(); read(id, [f], until=0.05); got = ask(id, [f]); check(got[0] == plain[0], name + ': nor when the question comes in the middle', got[1:])
        id, f = new(), add(); read(id, [f], 'あ'); got = ask(id, [f]); check(got[0] == plain[0] and got[1] == plain[1], name + ': nor a wrong guess of the language', got[1:])
        id, f, g = new(), add(), add('Etwas anderes. ' * 40); read(id, [f]); part = read(id, [f, g], until=0.01); read(id, [f, g]); got = ask(id, [f, g]); check(got[0] == two[0] and got[1] < 40 and part > 0.5, name + ': one more file is read behind the first', [got[1:], part])
        id, f, g = new(), add(), add('Etwas anderes. ' * 40); read(id, [f, g], until=0.05); s.ask('DELETE', '/api/files/' + g); t = time.time()
        while inside(id) and time.time() - t < 5: time.sleep(0.01)
        check(not inside(id), name + ': what was read of a removed file is gone', inside(id)); got = ask(id, [f]); check(got[0] == plain[0], name + ': and the rest is answered', got[1:])
        id, f, other = new(), add(), new(); read(id, [f], until=0.05); check(ask(other, [], 'Hm?')[2] == 'done' and set(inside(id)) <= {'memory.kv', 'memory.rec'}, name + ': another question goes first', inside(id)); read(id, [f]); got = ask(id, [f]); check(got[0] == plain[0] and got[1] < 40, name + ': then it is read again', got[1:])
        check(json.loads(s.ask('POST', '/api/early', {'chat': id, 'files': [add()], 'text': 'a'})[1]) == {'done': 1} and [s.ask('POST', '/api/early', {'chat': c, 'files': [x], 'text': 'a'})[0] for c, x in (('../x', add()), ('1-98', '1-1'))] == [400, 400], name + ': only for a new conversation and files that are there')
        old, id, f, g = '2-1', '2-2', add(), add(); read(old, [g]); t = time.time(); read(id, [f]); t = time.time() - t; late = read(old, [g], until=0); got = ask(id, [f]); check(got[0] == plain[0] and got[1] < 40 and late == 0 and t < 8, name + ': the newest window counts, not one that is left open', [got[1:], late, t])
        id, f = new(), add(); read(id, [f], until=0.05); s.end(); there = inside(id); s.start(); check(there and not inside(id) and os.path.exists(os.path.join(d, other)), name + ': after a crash nothing of it is left', [there, inside(id)]); check(ask(id, [f])[0] == plain[0], name + ': and it can be asked')

with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as d:
    sub = lambda x: os.path.join(d, x); talks, tiny, llama = at_once([lambda: make(program, d, 'talks', 'qwen4exp', SCRIPT), lambda: make(program, d, 'tiny', 'qwen4exp'), lambda: make(program, d, 'llama', 'llama')])
    def part(what, f, *a):
        try: f(*a)
        except Exception as e: check(False, what, repr(e))
    for _ in at_once([lambda: part('requests', requests, talks, sub('a')), lambda: part('control', control, talks, sub('b')), lambda: part('renewed', renewed, talks, sub('renewed')), lambda: part('pictures', pictures, talks, sub('p')), lambda: part('qwen4exp', memory, 'qwen4exp', tiny, sub('c')), lambda: part('llama', memory, 'llama', llama, sub('e')), lambda: part('early', early, 'early qwen4exp', tiny, sub('f')), lambda: part('early', early, 'early llama', llama, sub('g'))]): pass
sys.exit(check.bad != 0)
