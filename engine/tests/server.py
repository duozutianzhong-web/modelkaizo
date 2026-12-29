# The server from outside: conversations, whose they are, stopping, retrying, deleting, coming back after a crash, the way back to plain files, and requests that are broken or come from somewhere else.
# server.py PROGRAM
import base64, copy, http.client, os, re, shutil, socket, struct, subprocess, sys, tempfile, threading, time, traceback, zlib
from tools import *
program = os.path.abspath(sys.argv[1]); check = Checks()
ANSWER = 'はい、どうぞ。\n'; SCRIPT = json.dumps({'</think>': ANSWER, ANSWER: '<|im_end|>', '<think>': 'tick ', 'tick ': 'tick '})  # thinks without end, or answers at once

ROUND = json.dumps({'</think>': 'Es war einmal ', 'Es war einmal ': '!=', '!=': '!='})  # falls into the same words for ever
WORDS = ['Der ', 'alte ', 'Mann ', 'sah ', 'lange ', 'aus ', 'dem ', 'Fenster ', 'und ', 'sagte ', 'kein ', 'Wort. ']; LINE = ''.join(WORDS); SCENE = json.dumps({'</think>': 'Es war einmal. ', 'Es war einmal. ': WORDS[0], **dict(zip(WORDS, WORDS[1:] + WORDS[:1]))})  # or into the same sentence

def chain(*l): return json.dumps(dict(zip(('</think>', *l), (*l, '<|im_end|>'))))
TALE = ['Der %s ging durch die Stadt am Meer. \n' % x for x in ('Wirt', 'Koch', 'Hund', 'Hirt', 'Graf', 'Bote', 'Narr', 'Dieb', 'Fischer', 'Bauer')]; LINES = chain('「Ja, Frau Meier.」', ' ', *TALE, '1. 「J」a, Frau Koch.」'); SAME = chain('1. ', '「Ja, Herr.」', '\n', *TALE); PLAIN = chain('「Ja, Herr.」 ', *TALE); CLAIM = json.dumps({'：': '</think>', '</think>': '物語を書き直したよ。', '物語を書き直したよ。': '<|im_end|>'})  # its plan ends at once
LEAK = ['ウェブ検索を実行します。\n', 'queries:\n', '- 海辺の町\n\n']; LEAKS = chain(*LEAK, *TALE); LEAKED = chain(*LEAK); LONG = LEAK[:2] + ['- Ort %d\n' % i for i in range(1500)]
PLAN = ['つまらない、という指摘は、みんなが歩くだけの受動的な物語だったから。だから、歩く人を減らす。場面は四つ。前の版の「海」は最後に使う。\n\n']; PLANNED = json.dumps({'：': '</think>', **json.loads(chain(*PLAN, *TALE))})  # the same text is a story and an answer with lines of speech

def idle(s, within=10):  # how long until nothing is being written any more
    t = time.time()
    while s.get('/api/status')['busy']:
        if time.time() - t > within: raise RuntimeError('still busy')
        time.sleep(0.02)
    return time.time() - t
def thinking(s, id=''):  # begins an answer that does not end; returns once it is under way
    e = s.events(id, 'x', effort='high', max_tokens=1e6, max_thoughts=1e6); head = next(e); assert head['type'] == 'chat', head
    thought = ''
    while not thought.startswith('tick tick'): thought += next(x['delta'] for x in e if x['type'] == 'think')
    return head['id'], e

def requests(pack, d):
    with Server(program, pack, d) as s:
        here_, there = f'127.0.0.1:{s.port}', 'http://evil.example'; id = s.say(text='短く').id; path = '/api/chats/' + id
        page = lambda name: open(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'web', name), 'rb').read(); check(s.ask('GET', '/') == (200, page('index.html')) and s.ask('GET', '/index.html?x')[1] == page('index.html') and s.ask('GET', '/monitor')[1] == page('monitor.html') and s.ask('GET', '/changes.json')[1] == page('changes.json'), 'the pages are delivered as they are')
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
        check(set(got) == {404} and os.path.exists(os.path.join(d, 'keep')), 'odd names of conversations', got); check([x['type'] for x in s.live('../keep')] == ['none'], 'nor is anything to be heard of them')
        for what, body in {'nothing': b'', 'half an object': b'{"text": "a', 'text behind it': b'{"text": "a"} x', 'a list': b'[1]', 'no text': b'{}', 'a number as text': b'{"text": 5}', 'a thousand lists': b'[' * 1000, 'wrong escape': b'{"text": "\\u12"}'}.items(): check(s.ask('POST', '/api/send', body)[0] == 400, 'broken: ' + what)
        check(s.ask('POST', '/api/send', {'chat': '1-1', 'text': 'x'})[0] == s.ask('POST', '/api/send', {'chat': '../x', 'new': True, 'text': 'x'})[0] == 404 and s.ask('POST', '/api/send', {'again': True})[0] == 400 and len(s.get('/api/chats')) == 1, 'an unknown conversation cannot be continued, an empty one not be retried'); check([x['type'] for x in s.live(id)] == ['none'], 'nothing to listen to')
        def raw(data, close=True):  # what comes back until the server hangs up
            with socket.create_connection(('127.0.0.1', s.port), 10) as c:
                try:
                    c.sendall(data); close and c.shutdown(socket.SHUT_WR); r = b''
                    while b := c.recv(65536): r += b
                    return r
                except ConnectionError: return b''
        host = f'Host: {here_}\r\nX-Secret: {s.me}\r\n'.encode()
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
        t = s.say(text='x', effort='high', max_tokens=600); check(240 <= t.done['thoughts'] < 300 and t.done['hurried'], 'thoughts that only go round are ended, and the reply begins', t.done)
        t = s.say(text='x', effort='low', max_tokens=7); check(t.thought == 'tick ' * 7 and t.text == '' and t.done['stopped'] and t.done['tokens'] == 7, 'ends at the number of tokens allowed', t.events[-1])
        id, e = thinking(s); r = s.get('/api/status'); check(r['busy'] and r['answering'] == id and s.get('/api/chats/' + id)['live'], 'says that it is busy', r); check(s.ask('POST', '/api/send', {'chat': id, 'text': 'x'})[0] == 400, 'one answer at a time in a conversation')
        w = s.events(text='x'); other = next(w)['id']; got = next(w); check(got['type'] == 'waiting' and got['before'] == 1 and s.get('/api/status')['waiting'] == [other], 'another one waits', got)
        u = s.events(text='y'); third = next(u)['id']; s.stop(third); check(list(u)[-1]['type'] == 'withdrawn' and s.ask('GET', '/api/chats/' + third)[0] == 404, 'a question that waits can be withdrawn')
        t = time.time(); s.stop(id); last = list(e)[-1]; check(last['type'] == 'done' and last['stopped'] and time.time() - t < 5, 'stops at once', last); got = Answer([{'type': 'chat', 'id': other}, *w]); check(got.text == ANSWER and not got.done['stopped'], 'then it is the turn of the other one', got.events[-1])
        m = s.get('/api/chats/' + id)['messages']; check(m[-1]['stopped'] and m[-1]['think'].startswith('tick tick') and m[-1]['tokens'] == last['tokens'], 'what was written before stopping is kept', [m, last]); check(s.say(id, 'weiter').text == ANSWER, 'goes on after stopping')
        s.stop(); s.stop(id); check(s.say(id, 'noch einmal').text == ANSWER, 'stopping while nothing is written does no harm')
        id, e = thinking(s); e.close(); time.sleep(0.3); one, two = s.live(id), s.live(id); got = [next(x for x in l if x['type'] == 'think')['delta'] for l in (one, two)]; check(s.get('/api/status')['answering'] == id and all(x.startswith('tick tick') for x in got), 'goes on when nobody listens, and anyone can listen again from the beginning', got)
        s.stop(id); got = [''.join(x.get('delta', '') for x in l) for l in (one, two)]; idle(s); check(s.get('/api/chats/' + id)['messages'][-1]['stopped'], 'and it can still be stopped')
        id, e = thinking(s); check(s.ask('DELETE', '/api/chats/' + id)[0] == 200 and list(e)[-1]['type'] == 'deleted', 'a conversation can be deleted while an answer is written'); idle(s); check(not os.path.exists(os.path.join(home(d), id)), 'and its files are gone')
        a = s.say(text='x', key='k1'); n = len(s.get('/api/chats/' + a.id)['messages']); e = list(s.events(a.id, 'x', key='k1')); check([x['type'] for x in e] == ['none'] and len(s.get('/api/chats/' + a.id)['messages']) == n == 2, 'a question that arrives twice is asked once', e)
        id, e = thinking(s); s.end(); s.start(); m = s.get('/api/chats/' + id)['messages']; check([x['role'] for x in m] == ['user'] and s.say(id, 'noch da?').text == ANSWER, 'goes on after a crash in the middle of an answer', m)
        n = len(s.get('/api/chats')); ok = s.ask('DELETE', '/api/chats/' + id)[0] == 200; check(ok and len(s.get('/api/chats')) == n - 1 and s.ask('GET', '/api/chats/' + id)[0] == 404 and not os.path.exists(os.path.join(home(d), id)), 'a deleted conversation is gone'); check(s.say(text='x').text == ANSWER, 'and a new one can begin')

def renewed(pack, d):  # a deleted conversation is still being answered when a new one of the same name begins
    with Server(program, pack, d) as s:
        def send(method, path, body=b''): c = socket.create_connection(('127.0.0.1', s.port)); c.sendall(f'{method} {path} HTTP/1.1\r\nHost: 127.0.0.1:{s.port}\r\nX-Secret: {s.me}\r\nContent-Type: application/json\r\nContent-Length: {len(body)}\r\n\r\n'.encode() + body); return c
        ask = lambda id, text: send('POST', '/api/send', json.dumps({'chat': id, 'new': True, 'text': text, 'options': {'effort': 'high', 'max_tokens': 1e6, 'max_thoughts': 1e6}}).encode())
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
                if s.ask('POST', '/api/send', {'chat': x, 'new': True, 'text': 'x'})[0] != 400 or s.stop(x)[0] != 200 or s.ask('GET', '/api/chats/' + x)[0] != 404: lost.append('stopping it')
            for c in open_: c.close()
            for z in (y, x): s.stop(z)
            idle(s)
        check(tried > 3 and not lost, 'a new conversation is not deleted with the one that had its name', [tried, lost]); check(s.say('1-0', 'x', new=True).text == ANSWER and s.p.poll() is None, 'and the server goes on')
    for id, text in {'7-7': {'id': '7-7', 'title': 'Apfel'}, '7-8': {'messages': [{'role': 'user', 'text': '', 'files': []}, {'text': 'Apfel'}]}}.items(): os.makedirs(os.path.join(d, 'odd', id)); json.dump(text, open(os.path.join(d, 'odd', id, 'chat.json'), 'w'))
    with Server(program, pack, os.path.join(d, 'odd')) as s:  # what a conversation from before holds may be anything
        s.me = json.loads(s.ask('POST', '/api/enter', {'code': re.search(r'#code=(\w+)', s.words())[1]})[1])['secret']; got = [s.ask('GET', '/api/chats')[0], s.ask('POST', '/api/find', {'text': 'Apfel'})[0], s.ask('GET', '/api/chats/7-7')[0], s.ask('POST', '/api/send', {'chat': '7-8', 'again': True, 'text': 'x'})[0]]
        check(got == [200, 200, 400, 200] and s.p.poll() is None, 'one without messages is told and does no harm', got)

def clash(pack, d):  # a conversation from before and a new one have the same name: both stay
    old = lambda where, text, **more: (os.makedirs(where), json.dump({'title': text, 'updated': 1, 'messages': [{'role': 'user', 'text': text}], **more}, open(os.path.join(where, 'chat.json'), 'w')))
    enter = lambda s: json.loads(s.ask('POST', '/api/enter', {'code': re.findall(r'#code=(\w+)', s.words())[-1]})[1])['secret']; own = os.path.join(d, 'own'); there = os.path.join(d, 'there')
    with Server(program, pack, own) as s:
        s.me = enter(s); s.say('7-7', 'neu', new=True); s.end(); old(os.path.join(own, '7-7'), 'alt', id='7-7'); s.start(); l = s.get('/api/chats'); got = {c['title']: [m['text'] for m in s.get('/api/chats/' + c['id'])['messages']][:1] for c in l}
        check(got == {'neu': ['neu'], 'alt': ['alt']} and '7-7' in [c['id'] for c in l if c['title'] == 'neu'] and not os.path.exists(os.path.join(own, '7-7')), 'the one from before gets another name if its own is taken', [l, got])
        id = next(c['id'] for c in l if c['title'] == 'alt'); check(s.say(id, 'weiter').text == ANSWER and len(s.get('/api/chats/' + id)['messages']) == 3, 'and goes on')
    with Server(program, pack, there, '--shared') as s:  # taken only while the old one is being encrypted
        s.say('7-7', 'neu', new=True); h = home(there); s.end(); old(os.path.join(h, '.old-7-7'), 'alt', id='7-7'); shutil.copytree(os.path.join(h, '7-7'), os.path.join(h, '.new-7-7')); s.start()
        check(s.get('/api/chats/7-7')['title'] == 'neu' and json.load(open(os.path.join(there, '7-7', 'chat.json')))['title'] == 'alt' and [x for x in os.listdir(h) if x[0] == '.'] == [], 'or stays plain if that happens meanwhile', os.listdir(h))
        code = re.search(r'#code=(\w+)', subprocess.run([program, 'code'], capture_output=True, encoding='utf-8', env=s.env, timeout=60).stdout)[1]; r = json.loads(s.ask('POST', '/api/enter', {'code': code})[1]); check((r['adopted'], r['left']) == (1, 0) and sorted(c['title'] for c in s.get('/api/chats')) == ['alt', 'neu'], 'and can still be taken over', r)

def limited(pack, d):  # what `serve` may use is said on its command line. The rest is in start/update.py
    with Server(program, pack, d) as s:
        him = s.me; s.me = json.loads(s.ask('POST', '/api/enter', {'code': re.search(r'#code=(\w+)', s.words())[1]})[1])['secret']; r = s.get('/api/limits'); a = s.ask('POST', '/api/limits', {'threads': 1}); check(r['fixed'] and r['ram']['now'] == 1 and r['threads']['now'] == 1 and s.get('/api/status')['limits']['fixed'] and s.get('/api/load')['limits']['fixed'] and a[0] == 400 and '--threads' in json.loads(a[1])['error'], 'the limits of memory and cores are told to whose PC it is, and who starts `serve` gives them', [r, a])
        got = [s.ask(m, '/api/limits', b, h)[0] for m, b in (('GET', None), ('POST', {'threads': 1})) for h in ({'X-Secret': him}, {'X-Relay': '1'}, {'Via': '1'}, {'Origin': 'http://evil.example'}, {'Sec-Fetch-Site': 'cross-site'})]; check(got == [403] * 10 and s.ask('POST', '/api/limits', {'threads': 1}, {'Content-Type': 'text/plain'})[0] == 400, 'and to nobody else', got)
    with Server(program, pack, os.path.join(d, 'shared'), '--shared') as s: check(s.ask('GET', '/api/limits')[0] == s.ask('POST', '/api/limits', {'threads': 1})[0] == 403 and 'limits' not in s.get('/api/status') and 'limits' not in s.get('/api/load'), 'nor to anybody where several people come')

def unreadable(pack, d):  # what goes wrong with a file is told without where it lies, which is only for whoever runs the program
    with Server(program, pack, d, '--shared') as s:
        put = lambda text: json.loads(s.ask('POST', '/api/files', {'name': 'a', 'text': text})[1])['id']; f, g = put('eins'), put('zwei'); id = Answer(list(s.listen('/api/send', {'text': 'x', 'files': [f], 'options': {'temperature': 0}}))).id; idle(s); s.ask('POST', '/api/rules', {'text': 'r'}); h = home(d)
        def spoil(n): open(os.path.join(h, n), 'ab').write(b'x'); return n
        told = lambda r: json.loads(r)['error']; lines = {}
        n = spoil('.rules'); lines[n] = [told(s.ask('GET', '/api/rules')[1]), list(s.events(id, 'y'))[-1].get('message', '')]; n = spoil(f'{id}/files/{f}'); lines[n] = [told(s.ask('GET', f'/api/chats/{id}/files/{f}')[1])]
        n = spoil(f'.files/{g}'); lines[n] = [told(s.ask('POST', '/api/send', {'text': 'x', 'files': [g]})[1])]; n = spoil(f'{id}/chat.json'); lines[n] = [told(s.ask('GET', '/api/chats/' + id)[1])]
        b = copy.copy(s); b.me = secrets.token_hex(32); b.ask('POST', '/api/rules', {'text': 'r'}); his = next(x for x in os.listdir(d) if re.fullmatch('[0-9a-f]{32}', x) and x != os.path.basename(h)); open(os.path.join(d, his, '.files'), 'w').close(); lines[his] = [told(b.ask('POST', '/api/files', {'name': 'a', 'text': 'b'})[1])]
        said = s.words().replace('\\', '/'); check(all(re.search('[ぁ-ん]', x) and not any(y in x for y in (d, h, n, '/', '\\')) for n, l in lines.items() for x in l), 'an error with a file names no path', lines); check(all(n in said for n in lines), 'but the program does, where it runs', [list(lines), said])

def puts_off(pack, d):  # where every pass takes long a question does not wait until the model has learned when to search
    how = ('--search', 'https://127.0.0.1:1/', '--ctx', '4096'); need = os.path.join(d, '.need.json'); kept = lambda: json.load(open(need)) if os.path.exists(need) else {}
    with Server(program, pack, d, *how, env={'MK_SLOW': '0.1'}) as s:
        t = time.time(); a = s.say(text='kurz', max_tokens=4); took = time.time() - t; r = kept(); check(a.done['type'] == 'done' and 10 < took < 40 and 'weights' not in r and r.get('seen'), 'the question goes first, and what was learned until then is kept', [took, r])
    with Server(program, pack, d, *how, env={'MK_SLOW': '0.1'}) as s:
        t = time.time(); s.say(text='kurz', max_tokens=4); more = kept(); check(time.time() - t < 14 and more['seen'][:len(r['seen'])] == r['seen'], 'after a new start it does not wait again', [time.time() - t, more])
        while 'weights' not in kept() and time.time() - t < 60: time.sleep(0.2)
    late = kept(); os.remove(need)
    with Server(program, pack, d, *how) as s: idle(s, 60)
    once = kept(); check('weights' in late and late['model'] == once['model'] and late['able'] == once['able'] and all(abs(x - y) < 1e-3 * (1 + abs(y)) for x, y in zip(late['weights'] + [late['limit'], late['clear']], once['weights'] + [once['limit'], once['clear']])), 'when nobody asks it learns the rest, and the same as in one go', [late, once])

def starts(pack, d):  # what is read ahead for one person: each has a key of its own, or who sees the disk would see where two of them are alike
    with Server(program, pack, d, '--shared', '--search', 'https://127.0.0.1:1/', '--ctx', '4096') as s:
        say = lambda effort: (idle(s, 60), s.say(text='hi', search=True, effort=effort, max_tokens=12), idle(s, 60))[1].events[-1]['read_tokens']
        idle(s, 60); s.ask('POST', '/api/rules', {'text': 'kurz'}); first = [say(e) for e in ('off', 'low')]; h = home(d); a, b = (os.path.join(h, x) for x in os.listdir(h) if x.startswith('.start-')); s.end(); c = os.path.join(h, 'c'); os.rename(a, c); os.rename(b, a); os.rename(c, b); s.start()
        again = [say(e) for e in ('off', 'low')]; said = s.words(); check(all(os.path.basename(x) + '/state: cannot be decrypted' in said for x in (a, b)) and again == first, 'no two beginnings share a key, and one that cannot be opened is read again', [first, again, said])
        s.end()
        for x in (a, b): kv = os.path.join(x, 'memory.kv'); c = bytearray(open(kv, 'rb').read()); c[100::4096] = bytes(y ^ 1 if y else 0 for y in c[100::4096]); open(kv, 'wb').write(c)
        s.start(); n = lambda: s.words().count('The conversation is read again'); then = [say(e) for e in ('off', 'low')], n() - said.count('The conversation is read again'); more = [say(e) for e in ('off', 'low')], n() - said.count('The conversation is read again'); check(then == more == (first, 2), 'a beginning whose memory is damaged is noticed, once, and read again', [first, then, more, s.words()])

def owners(pack, d):  # people side by side: what is not theirs does not exist for them
    old = {'id': '7-7', 'title': 'von frueher', 'updated': 1, 'messages': [{'role': 'user', 'text': 'altes Geheimnis'}, {'role': 'assistant', 'text': 'alte Antwort', 'tokens': 2, 'seconds': 1}]}
    os.makedirs(os.path.join(d, '7-7')); json.dump(old, open(os.path.join(d, '7-7', 'chat.json'), 'w')); open(os.path.join(d, '.rules'), 'w').write('alte Regel')
    with Server(program, pack, d, '--shared') as s:
        b = copy.copy(s); b.me = secrets.token_hex(32); word = 'Quittenkompott'; used = {s.me, b.me}; folder = os.path.join(s.profile.name, 'modelkaizo')
        calls = lambda id: [('GET', '/api/chats/' + id, None), ('GET', f'/api/chats/{id}/live', None), ('GET', f'/api/chats/{id}/files/1-1', None), ('POST', '/api/chats/' + id, {'title': 'x'}), ('POST', '/api/send', {'chat': id, 'text': 'x'}), ('POST', '/api/send', {'chat': id, 'again': True}),
            ('POST', '/api/send', {'chat': id, 'more': True}), ('POST', '/api/stop', {'chat': id}), ('POST', '/api/answer-now', {'chat': id}), ('DELETE', '/api/chats/' + id, None)]
        every = calls('1-1') + [(m, '/api/' + p, x) for m, p, x in (('GET', 'status', None), ('GET', 'load', None), ('GET', 'load/3', None), ('GET', 'chats', None), ('GET', 'rules', None), ('POST', 'rules', {'text': 'x'}), ('POST', 'find', {'text': 'a'}), ('POST', 'files', {'name': 'a', 'text': 'b'}), ('GET', 'files/1-1', None), ('DELETE', 'files/1-1', None), ('POST', 'early', {'chat': '1-1', 'files': ['1-1'], 'text': 'a'}), ('POST', 'send', {'text': 'x'}), ('POST', 'code', {}), ('POST', 'enter', {'code': 'x'}), ('GET', 'nothing', None))]
        for what, x in {'none': '', 'half of one': s.me[1:], 'one and a half': s.me + 'a', 'large letters': 'A' * 64, 'other letters': 'g' * 64, 'only zeros': '0' * 64}.items():
            got = [s.ask(m, p, q, {'X-Secret': x}) for m, p, q in every]; check(all(c == 401 and json.loads(t).keys() == {'error'} and (not x or x.encode() not in t) for c, t in got), 'a secret that is none: ' + what, got)
        c = http.client.HTTPConnection('127.0.0.1', s.port); c.request('GET', '/api/chats'); check(c.getresponse().status == 401, 'and none at all'); c.close(); check(not s.get('/api/chats'), 'nothing has come of it')

        f = json.loads(s.ask('POST', '/api/files', {'name': word + '.txt', 'text': word})[1])['id']; send = lambda who, text, f: Answer(list(who.listen('/api/send', {'text': text, 'files': [f], 'options': {'temperature': 0}}))); own = send(s, word, f).id; s.ask('POST', '/api/rules', {'text': word}); waits = json.loads(s.ask('POST', '/api/files', {'name': 'b', 'text': word})[1])['id']
        id, e = thinking(s); time.sleep(1.2); mine, his = s.get('/api/load')['model'], b.get('/api/load'); r = b.get('/api/status')
        check(mine['doing'] == 'writing' and mine['reply'] > 1 and s.get('/api/status')['answering'] == id, 'who asked sees how it goes', mine); check(r['busy'] and not r['answering'] and not r['waiting'] and r['shared'] and not r['own'], 'others see that it is busy', r)
        check(his['model']['doing'] == 'busy' and not {'seconds', 'done', 'total', 'reply', 'speed', 'read_bytes', 'wait_ms', 'card', 'held', 'all'} & set(his['model']) and set(his['history']['doing']) <= {0, 4} and 'speed' not in his['history'], 'and no more on the page about the load', his)
        for x in (own, id): got = [(b.ask(*q), b.ask(*r)) for q, r in zip(calls(x), calls('5-5'))]; check(all(p == q or (p[0] == q[0] == 200 and p[1].replace(x.encode(), b'5-5') == q[1]) for p, q in got), "another's conversation is answered like one that never was", got)
        check([b.ask(*q)[0] for q in calls(own)][0] == 404, 'which is not found'); b.stop(); got = b.ask('POST', '/api/send', {'text': 'x', 'files': [waits]}); check(got == b.ask('POST', '/api/send', {'text': 'x', 'files': ['5-5']}) and got[0] == 400, "nor can another's file be sent", got); b.ask('DELETE', '/api/files/' + waits)
        check(not b.get('/api/chats') and not json.loads(b.ask('POST', '/api/find', {'text': word})[1]) and b.get('/api/rules')['text'] == '', 'he has nothing and finds nothing'); check(s.get('/api/status')['answering'] == id, 'and has stopped nothing')
        w = b.events(own, 'mein eigenes', new=True); check(next(w)['id'] == own and s.get('/api/status')['waiting'] == [] and b.get('/api/status')['waiting'] == [own], 'the same name twice, and who waits is not told'); s.stop(id); list(e); list(w)
        got = [[m['text'] for m in b.get('/api/chats/' + own)['messages']], s.get('/api/chats/' + own)['messages'][0]['text'], len(s.get('/api/chats')), s.ask('GET', f'/api/chats/{own}/files/{f}')[1].decode()]; check(got == [['mein eigenes', ANSWER], word, 2, word], 'everybody has his own', got); check(send(s, 'x', waits).text == ANSWER, 'his file is still there')
        b.ask('DELETE', '/api/chats/' + own); check(s.ask('GET', '/api/chats/' + own)[0] == 200, 'deleting takes away only what is his')

        enter = lambda who, code, **head: (lambda r: (r[0], json.loads(r[1])))(who.ask('POST', '/api/enter', {'code': code}, head)); made = lambda: json.loads(s.ask('POST', '/api/code', {})[1])['code']
        def slowly():
            with socket.create_connection(('127.0.0.1', s.port)) as c: c.sendall(f'GET /api/status HTTP/1.1\r\nHost: 127.0.0.1:{s.port}\r\nX-Secret: {b.me}\r\n'.encode()); time.sleep(0.1); c.sendall(b'A: ' + b'b' * 3000 + b'\r\n\r\n'); c.recv(100)
        passed = made(); got = [enter(b, passed + 'x'), enter(b, ''), enter(b, passed, **{'X-Relay': '1'}), enter(b, passed)]
        check([x[0] for x in got] == [403, 403, 403, 200] and got[3][1] == {'secret': s.me, 'own': False}, 'a code for another device, once', got); check(all(word not in str(x) and s.me not in str(x) for x in got if x[0] != 200), 'a wrong one tells nothing')
        if os.path.exists('/proc/self/mem'):
            for what, f in {'asking': lambda: b.get('/api/status'), 'a head in two parts': slowly, 'taking a code': lambda: enter(b, made())}.items():
                him, b.me = b.me, secrets.token_hex(32); f(); time.sleep(0.3); check(not (n := in_ram(s.p.pid, b.me[20:].encode())), 'no secret as text stays in RAM after ' + what, n); b.me = him
        def command(*a): r = subprocess.run([program, 'code', *a], capture_output=True, encoding='utf-8', env=s.env, timeout=60); return re.search(r'(\S+)/#code=(\w+)', r.stdout)
        check('altes' not in str([s.get('/api/chats'), b.get('/api/chats')]) and s.ask('GET', '/api/chats/7-7')[0] == 404 and os.path.exists(os.path.join(d, '7-7')), 'conversations from before belong to nobody')
        late = command(); name = os.path.join(folder, next(x for x in os.listdir(folder) if x.startswith('code-'))); kind, until = open(name).read().split(); check(3500 < int(until) - time.time() <= 3600, 'a code of the owner lasts an hour'); open(name, 'w').write(f'{kind} {int(time.time()) - 1}\n'); check(enter(b, late[2])[0] == 403 and not os.path.exists(name), 'and then no longer')
        spoilt = command(); check([enter(b, 'x')[0] for _ in range(10)] == [403] * 10 and enter(b, spoilt[2])[0] == 403, 'nor after many wrong ones'); link = command('https://some.example/'); check(link[1] == 'https://some.example', 'the link is for the address it is asked for', link)
        got = [enter(b, link[2], **{'X-Relay': '1'}), enter(b, link[2]), enter(s, link[2])]; check(got[0][0] == 403 and got[1] == (200, {'adopted': 1, 'left': 0}) and got[2][0] == 403, 'the conversations from before go to who has the code, once', got)
        check(b.get('/api/chats/7-7')['messages'][0]['text'] == 'altes Geheimnis' and b.get('/api/rules')['text'] == 'alte Regel' and s.ask('GET', '/api/chats/7-7')[0] == 404 and b.say('7-7', 'weiter').text == ANSWER, 'they are his, and go on')
        home_code = subprocess.run([program, 'code'], capture_output=True, encoding='utf-8', env={**s.env, **at_home(os.path.join(d, 'elsewhere'))}, timeout=60).stdout.split('=')[-1].strip(); check(enter(b, home_code)[0] == 403, 'who has another profile cannot make one'); nowhere(s, d, used, 'shared'); check(not os.path.exists(os.path.join(folder, 'secret')) and '#code=' not in s.words(), 'a shared one has no secret of its own')

    alone = os.path.join(d, 'alone'); os.makedirs(os.path.join(alone, '7-7')); json.dump(old, open(os.path.join(alone, '7-7', 'chat.json'), 'w'))
    with Server(program, pack, alone) as s:
        found = re.findall(r'#code=(\w+)', s.words()); enter = lambda code, **head: s.ask('POST', '/api/enter', {'code': code}, head); check(len(found) == 1, 'alone, it prints a link', s.words())
        got = [enter(found[0], **{h: '1'})[0] for h in ('X-Relay', 'X-Forwarded-For', 'Forwarded', 'Via', 'CF-Connecting-IP')]; check(got == [403] * 5, 'the secret of this PC never goes outside', got)
        code, text = enter(found[0]); me = json.loads(text); check(code == 200 and me['own'] and enter(found[0])[0] == 403, 'here it is given once', text); stranger = s.get('/api/status'); check(not stranger['own'] and not stranger['shared'] and s.ask('GET', '/api/chats/7-7')[0] == 404, 'who opens the page by hand is somebody else')
        s.me = me['secret']; check(s.get('/api/status')['own'] and s.get('/api/chats/7-7')['title'] == 'von frueher', 'and the conversations from before are his whose PC it is'); s.say(text='x'); check(s.get('/api/load')['model']['reply'] > 0, 'he sees all of the load')
        s.end(); s.start(); again = re.findall(r'#code=(\w+)', s.words())[-1]; check(json.loads(enter(again)[1]).get('secret') == me['secret'], 'the same after a new start'); kept = os.path.join(s.profile.name, 'modelkaizo', 'secret')
        if os.name != 'nt': check(os.stat(kept).st_mode & 0o77 == 0, 'only he can read it')
        nowhere(s, alone, {me['secret']}, 'alone', {kept} if os.name != 'nt' else set())
def relay(pack, eyes, d):  # see relay.mjs
    if not shutil.which('node'): return check(True, 'relay: left out, it needs node')
    os.makedirs(os.path.join(d, '7-7')); json.dump({'id': '7-7', 'title': 'von frueher', 'updated': 1, 'messages': [{'role': 'user', 'text': 'altes'}]}, open(os.path.join(d, '7-7', 'chat.json'), 'w'))
    with Server(program, pack, d, '--shared', '--vision', eyes) as s:
        said = lambda *a: subprocess.run([program, *a], capture_output=True, encoding='utf-8', env=s.env, timeout=60).stdout; link = said('link').strip(); code = re.search(r'https://some.example/#code=(\w+)&(e=\w+)\n', said('code', 'https://some.example')); check(code and code[2] == link, 'relay: the link names the engine', link); whole = f'https://some.example/#key=a-_b&{link}'; got = said('code', whole).strip().split('\n')[-1]; check(re.fullmatch(re.escape(whole) + r'&code=\w+', got), 'relay: and one link can have everything', got)
        p = subprocess.Popen(['node', os.path.join(os.path.dirname(os.path.abspath(__file__)), 'relay.mjs'), str(s.port), link, code[1]], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, encoding='utf-8'); out = []
        for l in p.stdout:
            if l.startswith('secret '):
                if not os.path.exists('/proc/self/mem'): continue
                time.sleep(0.3); n = in_ram(s.p.pid, l.split()[1][20:].encode()); check(not n, 'relay: no secret as text stays in RAM', n)
            elif l == 'restart\n': s.end(); s.start(); p.stdin.write('done\n'); p.stdin.flush()
            elif l.startswith(('ok ', 'FAILED')): print(l, end='', flush=True)
            else: out.append(l)
        check(p.wait() == 0, 'relay: all of it', ''.join(out) + s.words())
def in_ram(pid, x):  # how often; the first bytes of what was given back are written over at once
    n = 0
    with open(f'/proc/{pid}/mem', 'rb', 0) as m:
        for l in open(f'/proc/{pid}/maps'):
            where, how = l.split()[:2]; a, e = (int(v, 16) for v in where.split('-')); all = b''
            if not how.startswith('rw') or '[v' in l: continue
            try:
                m.seek(a)
                while len(all) < e - a and (p := m.read(e - a - len(all))): all += p
            except OSError: pass
            n += all.count(x)
    return n
def nowhere(s, d, used, what, but=()):  # in no file and nothing that was said
    s.end(); looks = [x for u in used for x in (u.encode(), u.upper().encode(), bytes.fromhex(u))]; files = [os.path.join(r, f) for top in (d, s.profile.name) for r, _, l in os.walk(top) for f in l]; got = [f for f in files if f not in but and any(x in open(f, 'rb').read() for x in looks)]
    check(len(files) > 3 and not got and not any(u in s.words().lower() for u in used), what + ': no secret is written anywhere', got)

def plain(pack, d):  # taking over conversations from before they were encrypted, and the way back
    old = {'id': '7-7', 'title': '前の題名 "x" 😀', 'updated': 1700000000000, 'messages': [{'role': 'user', 'text': '日本語 \\ <b>\n', 'files': [{'id': '8-8', 'name': 'a.txt', 'kind': 'text', 'size': 9, 'tokens': 4}]}, {'role': 'assistant', 'text': 'alte Ant', 'think': 'hm', 'tokens': 2, 'seconds': 1, 'stopped': True}]}
    was = {'7-7/chat.json': json.dumps(old).encode(), '7-7/files/8-8': json.dumps(old['messages'][0]['files'][0]).encode() + b'\n' + '一行目\r\n\0'.encode() + b'x' * 3000, '.rules': 'いつも短く。\r\n'.encode()}; chats = os.path.join(d, 'chats')
    for n, x in was.items(): p = os.path.join(chats, n); os.makedirs(os.path.dirname(p), exist_ok=True); open(p, 'wb').write(x)
    tree = lambda p: {os.path.relpath(os.path.join(r, f), p).replace(os.sep, '/'): open(os.path.join(r, f), 'rb').read() for r, _, l in os.walk(p) for f in l}
    def everything(s): return [s.get('/api/rules'), {c['id']: (c, s.get('/api/chats/' + c['id']), [s.ask('GET', f"/api/chats/{c['id']}/files/{f['id']}") for m in s.get('/api/chats/' + c['id'])['messages'] for f in m.get('files', [])]) for c in s.get('/api/chats')}]
    enter = lambda s: json.loads(s.ask('POST', '/api/enter', {'code': re.findall(r'#code=(\w+)', s.words())[-1]})[1])['secret']
    with Server(program, pack, chats) as s:
        def back(name, *a): r = subprocess.run([program, 'plain', os.path.join(d, name), *a, '--dir', chats], capture_output=True, encoding='utf-8', env=s.env, timeout=60); return r.returncode, r.stdout + r.stderr, tree(os.path.join(d, name))
        said = [l for l in s.words().splitlines() if '引き継ぎました' in l]; check(len(said) == 1 and '会話1件' in said[0] and 'はじめかた.md' in said[0], 'plain: it says how many old ones it has taken over', s.words())
        b = copy.copy(s); b.say(text='von jemand anderem'); s.me = enter(s); check(not set(was) & set(tree(chats)), 'plain: nothing of them is left as it was'); code, text, got = back('same'); check(code == 0 and got == was and '会話1件' in text and s.me not in text, 'plain: what was taken over comes back byte for byte', [text, list(got)])
        f = json.loads(s.ask('POST', '/api/files', {'name': 'neu', 'text': 'neue Datei'})[1])['id']; new = Answer(list(s.listen('/api/send', {'text': 'neu', 'files': [f], 'options': {'temperature': 0}}))).id; s.say('7-7', 'weiter'); id, e = thinking(s)
        code, text, got = back('busy'); check(code == 0 and json.loads(got[id + '/chat.json'])['messages'][0]['text'] == 'x' and s.get('/api/status')['answering'] == id, 'plain: also while an answer is written', text); s.stop(id); list(e); idle(s)
        now, before = everything(s), tree(chats); key = os.path.join(d, 'modelkaizoの鍵.txt'); open(key, 'w', encoding='utf-8', newline='').write(f'modelkaizoの会話の鍵です。\r\n{s.me}\r\n')
        code, text, got = back('all'); check(code == 0 and '会話3件' in text and set(got) == {'.rules', '7-7/chat.json', '7-7/files/8-8', new + '/chat.json', f'{new}/files/{f}', id + '/chat.json'}, 'plain: all of one person, and nothing else', [text, list(got)])
        if os.name != 'nt': top = os.path.join(d, 'all'); check(all(os.stat(os.path.join(r, x)).st_mode & 0o777 == 0o700 for r, l, _ in os.walk(top) for x in ['', *l]) and all(os.stat(os.path.join(r, x)).st_mode & 0o777 == 0o600 for r, _, l in os.walk(top) for x in l), 'plain: only for him')
        r = [back('file', key), back('text', s.me)]; check(all(c == 0 and g == got and s.me not in t for c, t, g in r), 'plain: the same with the saved key', [x[1] for x in r]); code, text, one = back('other', b.me); check(code == 0 and len(one) == 1 and 'von jemand anderem' in str(one), 'plain: another key gives what is his', text)
        r = [back('all'), back('none', secrets.token_hex(32)), back('none', s.me[1:])]; check([x[0] for x in r] == [1] * 3 and r[0][2] == got and not os.path.exists(os.path.join(d, 'none')) and s.me[1:] not in r[2][1], 'plain: no folder with anything in it, no unknown key, no half of one', [x[1] for x in r])
        check(tree(chats) == before, 'plain: the encrypted ones stay as they are'); s.end()
        for n in (new + '/chat.json', '7-7/files/8-8'): p = os.path.join(home_of(chats, new), n); x = bytearray(open(p, 'rb').read()); x[-1] ^= 1; open(p, 'wb').write(x)
        code, text, less = back('less'); check(code == 1 and '会話2件' in text and set(text.strip().split('読めなかったもの: ')[-1].split('、')) == {'7-7/files/8-8', new} and set(less) == set(got) - {new + '/chat.json', f'{new}/files/{f}', '7-7/files/8-8'}, 'plain: names what cannot be read and writes the rest', [text, list(less)])
    with Server(program, pack, os.path.join(d, 'all')) as s: s.me = enter(s); check(everything(s) == now, 'plain: and it can be taken over again', [everything(s), now]); check(s.say(id, 'weiter').text == ANSWER, 'plain: and goes on')
def home_of(d, id): return next(os.path.join(d, x) for x in os.listdir(d) if os.path.exists(os.path.join(d, x, id)))

def pictures(pack, d):  # as far as that goes with a model that cannot see
    with Server(program, pack, d, '--ctx', '4096') as s:
        def add(w=64, h=32, n=None, view='data:image/jpeg;base64,AAAA', rgb=None): return s.ask('POST', '/api/files', {'kind': 'image', 'name': 'a.png', 'size': 9, 'width': w, 'height': h, 'rgb': rgb or base64.b64encode(bytes(w * h * 3 if n is None else n)).decode(), 'view': view})
        code, text = add(); f = json.loads(text); check(code == 200 and f['tokens'] == 0 and f['width'] == 64 and not s.get('/api/status')['images'], 'a picture is taken, but not seen', text)
        bad = [add(n=100), add(w=0), add(w=1.5, n=144), add(rgb='%%%'), add(rgb='AAAA'), add(view='http://x/'), add(view='data:image/jpeg;base64,A\nB')]; check([c for c, _ in bad] == [400] * len(bad), 'damaged pictures are refused', bad)
        ask = lambda n: s.ask('POST', '/api/send', {'chat': '', 'text': '?', 'files': [json.loads(add()[1])['id'] for _ in range(n)], 'options': {'max_tokens': 3}}); code, text = ask(9); check(code == 400 and '8枚' in str(text if isinstance(text, str) else text.decode()), 'nine pictures at once are refused', text); check(ask(8)[0] == 200, 'eight are not')
        check(json.loads(s.ask('GET', '/api/files/' + f['id'])[1]) == {'done': 1} and s.ask('GET', '/api/files/1-1')[0] == 404 and s.ask('GET', '/api/files/..%2f1')[0] == 404, 'nothing to prepare without an encoder')
        s.ask('DELETE', '/api/files/' + f['id']); check(s.ask('GET', '/api/files/' + f['id'])[0] == 404, 'a removed picture is gone')

def sides(pack, eyes, d):  # two people with pictures and files that are prepared while they write: neither sees, uses, stops or waits for what is the other's
    chats = os.path.join(d, 'chats'); large, small, word = 512, 96, 'Quittenkompott '; line = lambda n, w=word: ' '.join(f'{x}. {w}{x * 7919 % 1000}' for x in range(n))
    with Server(program, pack, chats, '--shared', '--ctx', '16384', '--vision', eyes) as s:
        b = copy.copy(s); b.me = secrets.token_hex(32); ids = iter(range(1, 99)); new = lambda: f'1-{next(ids)}'; owner = lambda id: next((os.path.join(chats, x) for x in os.listdir(chats) if os.path.exists(os.path.join(chats, x, id))), '')
        def picture(who, w): return json.loads(who.ask('POST', '/api/files', {'kind': 'image', 'name': word + '.png', 'size': 9, 'width': w, 'height': w, 'rgb': base64.b64encode(random.randbytes(w * 3) * w).decode(), 'view': 'data:image/jpeg;base64,AAAA'})[1])['id']
        text = lambda who, t: json.loads(who.ask('POST', '/api/files', {'name': word + '.txt', 'text': t})[1])['id']
        look = lambda who, f: who.get('/api/files/' + f)['done']; read = lambda who, id, f, **o: json.loads(who.ask('POST', '/api/early', {'chat': id, 'files': f, 'text': 'a', 'options': o})[1])['done']
        def until(f, x=1, within=60):
            t = time.time()
            while (r := f()) < x:
                if time.time() - t > within: raise RuntimeError(f'only {r} after {within} s')
                time.sleep(0.02)
            return time.time() - t
        def send(who, id, files=(), text='x', **o): t = time.time(); a = Answer(list(who.listen('/api/send', {'chat': id, 'new': True, 'text': text, 'files': list(files), 'options': {'temperature': 0, **o}}))); a.took = time.time() - t; return a
        check(s.get('/api/status')['images'], 'sides: the model can see'); f = picture(s, large); until(lambda: look(s, f), 0.1); was = look(s, f)
        got = [(b.ask(m, '/api/files/' + f), b.ask(m, '/api/files/5-5')) for m in ('GET', 'DELETE')]; got.append(tuple(b.ask('POST', '/api/early', {'chat': '1-90', 'files': [x], 'text': 'a'}) for x in (f, '5-5'))); check(all(x == y for x, y in got) and got[0][0][0] == 404, "sides: another's picture is answered like one that never was", got)
        send(b, new()); until(lambda: look(s, f), 0.1); was = look(s, f); c = b.get('/api/chats')[0]['id']; b.stop(); b.stop(c); b.ask('DELETE', '/api/chats/' + c); now = look(s, f); check(was <= now < 1 and c not in [x['id'] for x in b.get('/api/chats')], 'sides: he stops nothing and need not wait for it', [was, now])
        got = send(b, new()); now = look(s, f); check(got.text == ANSWER and now < 1, "sides: a question goes before another's picture", [now, got.took]); until(lambda: look(s, f)); id = new(); got = send(s, id, [f])
        there = os.listdir(os.path.join(owner(id), id, 'files')); left = [x for x in os.listdir(os.path.join(owner(id), '.files')) if x.startswith(f)]; check(got.text == ANSWER and not got.all('seeing') and sorted(there) == [f, f + '.seen'] and not left, 'sides: what was seen goes along with the picture', [got.events[:3], there, left, s.words()])
        f = picture(s, large); until(lambda: look(s, f), 0.1); id = new(); e = s.listen('/api/send', {'chat': id, 'new': True, 'text': 'x', 'files': [f], 'options': {'temperature': 0}}); next(e); w = b.events(text='y'); next(w); s.stop(id); check(list(e)[-1]['type'] == 'withdrawn' and Answer([{'type': 'chat', 'id': ''}, *w]).text == ANSWER and look(s, f) < 1, 'sides: taken back, it is no longer in the way of others', look(s, f))
        check(look(s, f) < 1 and not os.path.exists(os.path.join(owner(f) or chats, id)), 'sides: and is his again'); until(lambda: look(s, f)); s.ask('DELETE', '/api/files/' + f)

        # Reading early. First how it is without: how much is read, and of what length the conversation is.
        p, q = line(200), line(200, 'Zwetschgen '); plain = send(s, new(), [text(s, p)]), send(b, new(), [text(b, q)]); n = [x.done['total'] for x in plain]; own = plain[1].id; long = plain[1].done['read_tokens']; more = b.say(own, 'weiter').done; again = b.say(own, 'weiter').done['read_tokens']; check(long > 2000 and again < 100, 'sides: files are read once', [long, again])
        id, f, g = new(), text(s, p), text(b, q); until(lambda: read(s, id, [f])); check(b.say(own, 'weiter').done['read_tokens'] == again, 'sides: a conversation goes on as if nothing were read early'); until(lambda: read(s, id, [f])); got = read(b, id, [g]); check(got == 0, "sides: what is read early is not another's", got)
        # Whoever came last is first, whatever his clock says, and a window that is left open and goes on asking stops nobody.
        first, last = '9-9', '1-89'; f_, g_ = text(s, p), text(b, q); until(lambda: read(s, first, [f_])); late = []; t = until(lambda: (late.append(read(s, first, [f_])), read(b, last, [g_]))[1]); late.append(read(s, first, [f_])); check(not any(late[1:]), "sides: another's window that is left open keeps nobody from reading early", [t, late])
        a = send(b, last, [g_]); check(a.done['total'] == n[1] and a.done['read_tokens'] < 40, 'sides: and it is used', a.done); until(lambda: read(s, first, [f_])); check(True, 'sides: then it is the turn of the other one again')
        until(lambda: read(s, id, [f])); a = send(b, id, [g]); check(a.text == ANSWER and a.done['total'] == n[1] and a.done['read_tokens'] == long, 'sides: a question of the same number from somebody else uses nothing of it', [a.done, long, n]); left = [x for x in os.listdir(chats) if os.path.exists(os.path.join(chats, x, id))]; check(len(left) == 1, 'sides: and it is thrown away', left)
        until(lambda: read(s, id, [f])); a = send(s, id, [f]); check(a.done['total'] == n[0] and a.done['read_tokens'] < 40, 'sides: whose it is has it', a.done)
        id, f = new(), text(s, line(550)); until(lambda: read(s, id, [f]), 0.05); a = send(b, new()); r = read(s, id, [f]); check(a.text == ANSWER and r < 1, 'sides: a question goes before what is read early', [a.took, r])
        g = picture(b, large); until(lambda: read(s, id, [f]), 0.05); look(b, g); t = [read(s, id, [f])]
        while t[-1] < 1 and len(t) < 3000: look(b, g); time.sleep(0.02); t.append(read(s, id, [f]))
        a = send(s, id, [f]).done; check(len(t) > 1 and t == sorted(t) and a['read_tokens'] < 40 and a['total'] > 9000, "sides: another's picture does not stop it", [t[:3], t[-3:], a]); until(lambda: look(b, g))
        # A conversation with pictures would have to be read again from its beginning: it stays in memory.
        id = new(); a = send(b, id, [g, text(b, q)]); f = text(s, p); time.sleep(0.5); got = [read(s, '1-91', [f]) for _ in range(20) if not time.sleep(0.05)]; r = b.say(id, 'weiter').done['read_tokens']; check(not any(got) and r < 100 < a.done['read_tokens'], "sides: nothing is read early at the cost of another's pictures", [got, r])
        send(s, new()); s.ask('POST', '/api/rules', {'text': word}); f = text(s, p); until(lambda: read(s, '1-92', [f]), 0.05); last = picture(s, small); until(lambda: look(s, last)); until(lambda: read(s, '1-92', [f]))

        # On disk, with work of every kind on it
        files = {os.path.join(r, x): open(os.path.join(r, x), 'rb').read() for r, _, l in os.walk(chats) for x in l}; looks = [x.encode() for x in (word.strip(), 'Zwetschgen', 'MKSEEN', 'data:image', 'AAAA\n', ANSWER, '"kind"')]
        found = [x for x, c in files.items() if any(l in c for l in looks) or any(l.decode() in x for l in looks[:2])]; ends = {x.rsplit('.', 1)[-1] for x in files}; flat = [x for x, c in files.items() if x.endswith('.seen') and len(zlib.compress(c)) < len(c)]; check({'seen', 'kv'} <= ends and not found and not flat, 'sides: nothing of it can be read on disk', [found, flat, ends])
        used = {s.me, b.me}; me = os.path.dirname(os.path.dirname(next(x for x in files if x.endswith(last)))); early_ = os.path.join(me, '1-92'); check(sorted(os.listdir(early_)) in (['memory.kv'], ['memory.kv', 'memory.rec']), 'sides: what is read early lies with its owner'); s.end()
        os.makedirs(os.path.join(chats, '1-93')); open(os.path.join(chats, '1-93', 'memory.kv'), 'wb').write(b'x' * 4096); os.makedirs(os.path.join(chats, '1-94')); json.dump({'id': '1-94', 'title': 'alt', 'updated': 1, 'messages': []}, open(os.path.join(chats, '1-94', 'chat.json'), 'w')); open(os.path.join(chats, '1-94', 'memory.kv'), 'wb').write(b'x' * 4096)
        before = set(files) | {os.path.join(chats, '1-94', x) for x in ('chat.json', 'memory.kv')}; s.start(); now = {os.path.join(r, x) for r, _, l in os.walk(chats) for x in l}; check({x for x in before - now} == {x for x in files if x.startswith(early_ + os.sep)} and not os.path.exists(early_) and not os.path.exists(os.path.join(chats, '1-93')), 'sides: after a crash only what was read early is gone', [sorted(before - now)])
        check(look(s, last) == 1, 'sides: and what was seen is kept')
        # The way back to plain files, and from there again: nothing is looked at twice.
        key = os.path.join(d, 'key'); open(key, 'w').write(b.me); r = subprocess.run([program, 'plain', os.path.join(d, 'out'), key, '--dir', chats], capture_output=True, env=s.env, timeout=60); old = os.path.join(d, 'out'); kept = os.path.join(old, id, 'files', g + '.seen'); check(r.returncode == 0 and open(kept, 'rb').read(6) == b'MKSEEN', 'sides: plain files have what was seen', r); nowhere(s, chats, used, 'sides')
    rest = os.path.join(old, '.files'); os.makedirs(rest); shutil.copy(kept, os.path.join(rest, g + '.seen')); shutil.copy(kept[:-5], os.path.join(rest, g)); open(os.path.join(rest, g + '.seen.tmp'), 'w').write('half'); shutil.copy(kept, os.path.join(rest, '3-3.seen'))
    with Server(program, pack, old, '--vision', eyes) as s:
        s.me = json.loads(s.ask('POST', '/api/enter', {'code': re.findall(r'#code=(\w+)', s.words())[-1]})[1])['secret']; there = home_of(old, id); got = sorted(os.listdir(os.path.join(there, '.files'))); check(got == [g, g + '.seen'] and not os.path.exists(rest) and not os.path.exists(os.path.join(old, id)), 'sides: an old folder is taken over with its pictures', got)
        check(not any(b'MKSEEN' in open(os.path.join(r, x), 'rb').read() for r, _, l in os.walk(old) for x in l) and s.get('/api/files/' + g)['done'] == 1, 'sides: encrypted, with what was seen'); s.say(text='x'); kept = lambda: {x: os.stat(os.path.join(there, id, 'files', x)).st_ino for x in os.listdir(os.path.join(there, id, 'files')) if x.endswith('.seen')}; was = kept(); a = s.say(id, again=True); check(a.text == ANSWER and was and kept() == was, 'sides: which is not looked at again', [was, kept()])
        s.ask('DELETE', '/api/chats/' + id); check(not os.path.exists(os.path.join(there, id)), 'sides: deleting takes away all of it')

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
        for x in ('state', 'state.prev'): os.path.exists(p := os.path.join(home(d), id, x)) and os.remove(p)
        s.end(); s.start(); check(s.say(id, q[0], **n).text != '', name + ': goes on from the text alone')
        for x in ('state', 'state.prev'): open(os.path.join(home(d), id, x), 'wb').write(b'\0' * 5000)
        s.end(); s.start(); check(s.say(id, q[1], **n).text != '', name + ': goes on when the saved state is damaged')

def early(name, pack, d):  # files that are read before the question is there: nothing the model reads may change
    n = dict(temperature=0, max_tokens=24); text = ' '.join(f'{x}. Zeile {x * 7919 % 1000}' for x in range(70)); ids = iter(range(1, 99))
    with Server(program, pack, d, '--ctx', '8192') as s:
        add = lambda t=text: json.loads(s.ask('POST', '/api/files', {'name': 'a.txt', 'text': t})[1])['id']
        def inside(id):  # it may be removed at any moment. While Windows does that nobody may look into it
            for last in [False] * 500 + [True]:
                try: return sorted(os.listdir(os.path.join(home(d), id)))
                except FileNotFoundError: return []
                except PermissionError:
                    if last: raise
                    time.sleep(0.01)
        def read(id, files, typed='a', until=1, **o):
            t = time.time()
            while (r := json.loads(s.ask('POST', '/api/early', {'chat': id, 'files': files, 'text': typed, 'options': o})[1])['done']) < until:
                if time.time() - t > 30: raise RuntimeError(f'only {r} is read')
                time.sleep(0.01)
            return r
        def typed(id, text, until=1, **o):
            t = time.time()
            while (r := json.loads(s.ask('POST', '/api/early', {'chat': id, 'files': [], 'text': text, 'typed': True, 'options': o})[1])['done']) < until:
                if time.time() - t > 30: raise RuntimeError(f'only {r} is read')
                time.sleep(0.01)
            return r
        def ask(id, files, q='Why?'):
            e = list(s.listen('/api/send', {'chat': id, 'new': True, 'text': q, 'files': files, 'options': n})); return (Answer(e).text, e[-1]['total'], os.path.getsize(os.path.join(home(d), id, 'tokens'))), e[-1]['read_tokens'], e[-1]['type']  # which tokens these are, `selftest` compares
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
        check(json.loads(s.ask('POST', '/api/early', {'chat': id, 'files': [add()], 'text': 'a'})[1]) == {'done': 1} and [s.ask('POST', '/api/early', {'chat': c, 'files': [x], 'text': 'a'})[0] for c, x in (('../x', add()), ('1-98', '1-1'))] == [404, 404], name + ': only for a new conversation and files that are there')
        # A long text in the input field, before it is sent.
        gone = lambda id: any(not inside(id) or time.sleep(0.01) for _ in range(500)); raw = lambda id: b''.join(open(os.path.join(home(d), id, x), 'rb').read() for x in inside(id))
        q = text + '. Und nun?'; whole = ask(new(), [], q); id = new(); typed(id, text); had = raw(id); left = inside(id); listed = [x['id'] for x in s.get('/api/chats')]; got = ask(id, [], q)
        check(got[0] == whole[0] and got[1] < 150 < 500 < whole[1], name + ': a long text that is read as it is typed changes nothing', [got[0] == whole[0], got[1:], whole[1:]])
        words = [x.encode(c) for x in ('Zeile 1', '. Zeile', 'Zeile ') for c in ('utf-8', 'utf-16-le')]; tokens = open(os.path.join(home(d), id, 'tokens'), 'rb').read()
        check(id not in listed and set(left) <= {'memory.kv', 'memory.rec'} and (had or name.endswith('llama')) and not any(w in had or w in tokens for w in words), name + ': and nobody can read it on the disk', [left, len(had)])
        if had:  # nor the tokens of it, four in a row, as numbers of any size
            ids_ = [int(x) for x in re.findall(r'\d+', subprocess.run([program, 'tokenize', pack], input=text.encode(), capture_output=True).stdout.decode())]; rows = [ids_[k:k + 4] for k in range(8, len(ids_) - 60, 7)]
            seen = [struct.pack(f'<4{k}', *x) for x in rows for k in 'HIQ' if k != 'H' or max(x) < 65536]; check(len(rows) > 20 and struct.pack('<4I', *rows[0]) in struct.pack(f'<{len(ids_)}I', *ids_) and not any(x in had for x in seen), name + ': nor its tokens', [len(rows), sum(x in had for x in seen)])
        id = new(); typed(id, text); part = typed(id, text + '. Noch eine Zeile. Und noch eine, die etwas laenger ist als die erste und hier endet', until=0.01); got = ask(id, [], q); check(got[0] == whole[0] and part > 0.8, name + ': nor what is typed behind it', [got[1:], part])
        id = new(); typed(id, text, until=0.05); got = ask(id, [], q); check(got[0] == whole[0], name + ': nor when it is sent in the middle', got[1:])
        id = new(); typed(id, 'Vorher. ' + text); got = ask(id, [], q); check(got[0] == whole[0], name + ': nor what was changed at its beginning', got[1:])
        id = new(); typed(id, text); s.ask('POST', '/api/early', {'chat': id, 'files': [], 'text': 'a'}); check(gone(id), name + ': taken out, it is gone', inside(id))
        id = new(); typed(id, text, until=0.05); s.ask('POST', '/api/early', {'chat': id, 'files': [], 'text': 'a'}); check(gone(id), name + ': also while it is being read', inside(id))
        id = new(); typed(id, text); t = time.time()
        while inside(id) and time.time() - t < 30: time.sleep(0.1)
        check(not inside(id) and time.time() - t < 15, name + ': and soon after the page is gone', [inside(id), time.time() - t])
        id, other = new(), new(); typed(id, text, until=0.05); check(ask(other, [], 'Hm?')[2] == 'done', name + ': an answer goes before it'); typed(id, text); got = ask(id, [], q); check(got[0] == whole[0] and got[1] < 150, name + ': then it is read again', got[1:])
        id = new(); r = s.ask('POST', '/api/early', {'chat': id, 'files': [], 'text': text, 'typed': True}, {'X-Forwarded-For': '1.2.3.4'}); time.sleep(0.5); check(not inside(id), name + ': not through a relay', [r[:2], inside(id)])
        if os.path.exists(f'/proc/{s.p.pid}/stat'):
            used = lambda: sum(map(int, open(f'/proc/{s.p.pid}/stat').read().rsplit(')', 1)[1].split()[11:13])) / os.sysconf('SC_CLK_TCK'); c, t = used(), time.time()
            for i in range(6): typed(new(), f'{i} ' + ' '.join(f'{x}. Zeile {x * 7919 % 1000}' for x in range(400)))
            c, t = used() - c, time.time() - t; check(c < 1.3 * t + 0.1, name + ': with one thread allowed it takes one', [c, t])
        for order in (text + '\n\nWrite a short story with these people.', 'この設定で物語を書いて。\n\n' + text):  # more is told before a story, and it is known when the text is read
            whole = ask(new(), [], order + ' Danke.'); id = new(); typed(id, order); got = ask(id, [], order + ' Danke.'); check(got[0] == whole[0] and got[1] < 150 < 500 < whole[1], name + ': a text with the order for a story is read as that', [got[0] == whole[0], got[1:], whole[1:]])
        talk = ''.join(f'「{x}. Zeile {x * 7919 % 1000}」\n' for x in range(100)); id = new(); r = json.loads(s.ask('POST', '/api/early', {'chat': id, 'files': [], 'text': talk, 'typed': True, 'options': n})[1]); time.sleep(0.5); check(not inside(id), name + ': a scene is not read before it is known what for', [r, inside(id)])
        whole = ask(new(), [], talk + '\n上の文章を要約して。'); typed(id, talk + '\n上の文章を要約して。'); got = ask(id, [], talk + '\n上の文章を要約して。'); check(got[0] == whole[0] and got[1] < 150 < whole[1], name + ': and then it is', [got[1:], whole[1:]])
        old, id, f, g = '2-1', '2-2', add(), add(); read(old, [g]); t = time.time(); read(id, [f]); t = time.time() - t; late = read(old, [g], until=0); got = ask(id, [f]); check(got[0] == plain[0] and got[1] < 40 and late == 0 and t < 8, name + ': the newest window counts, not one that is left open', [got[1:], late, t])
        id, f = new(), add(); read(id, [f], until=0.05); s.end(); there = inside(id); s.start(); check(there and not inside(id) and inside(other), name + ': after a crash nothing of it is left', [there, inside(id)]); check(ask(id, [f])[0] == plain[0], name + ': and it can be asked')

def scene(pack, d):  # also with a whole sentence, but not where it was to be said so often
    with Server(program, pack, d) as s:
        a = s.say(text='x', effort='off', max_tokens=3000); m = s.get('/api/chats/' + a.id)['messages'][-1]; check(a.done['repeats'] and a.done['tokens'] < 1000 and m['text'].strip() == ('Es war einmal. ' + LINE).strip(), 'a sentence that goes round stays once', [a.done, m['text'][:300]])
        b = s.say(text='Write it 1000 times', effort='off', max_tokens=a.done['tokens'] + 200); check(not b.done['repeats'] and b.text.count(LINE.strip()) > 5, 'what is wanted often is written often', [b.done, b.text[:200]])

def turns(pack, d):  # an answer that only repeats itself
    with Server(program, pack, d) as s:
        a = s.say(text='x', effort='off', max_tokens=1000); m = s.get('/api/chats/' + a.id)['messages'][-1]; cut = a.all('cut'); check(a.done['tokens'] < 200 and a.done['repeats'] and a.done['stopped'] and not a.done['more'], 'an answer that repeats itself is ended', a.done)
        check(m['text'] == 'Es war einmal !=' and m['repeats'] and len(cut) == 1 and a.text == m['text'] + cut[0]['text'] and set(cut[0]['text']) == set('!='), 'what it repeated is kept and shown once', [m, cut])
        b = s.say(a.id, 'y', effort='off', max_tokens=5); check(b.done['read_tokens'] < 200 and b.text.startswith('Es war einmal !=') and not b.done['repeats'], 'nor before the model at the next question', b.done)
        idle(s); s.end(); s.start(); check([x.get('text') for x in s.get('/api/chats/' + a.id)['messages']] == ['x', 'Es war einmal !=', 'y', b.text], 'and the conversation is whole', s.get('/api/chats/' + a.id))

def claims(pack, d):  # it says that it has written the story, and shows none
    told = '灯台守の美咲は、毎晩ひとりで階段をのぼった。\n\n' + '波の音が高くなり、美咲は船のために灯りを大きくした。' * 12; asks = lambda x: {'role': 'user', 'text': x}
    os.makedirs(os.path.join(d, '7-7')); json.dump({'id': '7-7', 'title': '灯台', 'updated': 1, 'messages': [asks('灯台の短い物語を書いて'), {'role': 'assistant', 'think': '', 'text': told}]}, open(os.path.join(d, '7-7', 'chat.json'), 'w'))
    with Server(program, pack, d) as s:
        s.me = json.loads(s.ask('POST', '/api/enter', {'code': re.search(r'#code=(\w+)', s.words())[1]})[1])['secret']; r = s.say('7-7', '最初から書き直して', max_tokens=60, effort='off'); m = s.get('/api/chats/7-7')['messages']
        check('書き直したよ' in r.text and '物語は書かれていません' in r.text and m[-1]['text'] == r.text and not m[1].get('rejected'), 'a story that is only claimed: the program says so, the one before counts', [r.text, m]); r = s.say('7-7', '前の版に戻して', max_tokens=20, effort='off'); check(r.text == told, 'and it is no version', r.text)

def plans(pack, d):  # its plan stands before the story
    with Server(program, pack, d) as s:
        n = dict(max_tokens=400, effort='off'); a = s.say('', '海辺の町の短い物語を書いて', **n); tale = ''.join(TALE).strip()
        for q, first in ('つまらない。書き直して', ''), ('話が支離滅裂。書き直して', PLAN[0].split('。')[0] + '。\n\n'):  # a word about what was wrong is only asked for if something is
            r = s.say(a.id, q, **n); m = s.get('/api/chats/' + a.id)['messages'][-1]; shown = ''; early = False
            for e in r.events:
                if e['type'] == 'text': shown += e['delta']
                if e['type'] == 'cut': early = shown.endswith(e['text']) and len(shown) < len(PLAN[0]) + len(tale); shown = shown[:len(shown) - len(e['text'])]
            check(early and shown.strip() == first + tale == m['text'].strip() and m.get('preface', 0) == len(first.encode()), 'a plan before the story is taken back while it writes on: ' + q, [shown, m])
        s.say(a.id, '書き直して', **n); b = s.say(a.id, '前の版に戻して', **n); check(b.text.strip() == tale, 'and the version that comes back has no word about it', b.text)

def leaks(before, alone, d):  # a search written as text: before a story it is taken back, instead of one the story is asked for once more
    for pack, tries in (before, 1), (alone, 2):
        with Server(program, pack, os.path.join(d, str(tries)), '--search', 'https://127.0.0.1:1/') as s:
            n = dict(max_tokens=400, effort='off', search=True); tale = ''.join(TALE).strip() if tries == 1 else ''.join(LEAK).strip(); a = s.say('', '海辺の町の短い物語を書いて', **n); m = s.get('/api/chats/' + a.id)['messages'][-1]; shown = ''
            for e in a.events:
                if e['type'] == 'text': shown += e['delta']
                if e['type'] == 'cut': check(shown.endswith(e['text']) and e['text'].startswith(LEAK[0]), 'only that is taken back', [shown, e]); shown = shown[:len(shown) - len(e['text'])]
            check(len(a.all('cut')) == 1 and shown.strip() == tale == m['text'].strip() and LEAK[0] not in json.dumps(m.get('steps', []), ensure_ascii=False), 'a search written as text %s a story' % ('before' if tries == 1 else 'instead of'), [shown, m])
            b = s.say('', '漁師と少年の短い物語。漁師は秘密を持つ。', **n); check(len(b.all('cut')) == 1 and s.get('/api/chats/' + b.id)['messages'][-1]['text'].strip() == tale, 'and where the story is only named', b.text)
            whole = ''.join(LEAK + TALE * (tries == 1)).strip(); idle(s)
            for what, q, o in (('that is asked about', 'ウェブ検索が出てくる短い物語を書いて', n), ('in an answer', '海の色は', n), ('when nothing can be searched', '海辺の町の短い物語を書いて', {**n, 'search': False})): b = s.say('', q, **o); check(not b.all('cut') and b.text.strip() == whole, 'loses no word ' + what, b.text)
            b = s.say('', '海辺の町の短い物語を書いて', **{**n, 'max_tokens': 2}); check(not b.all('cut') and b.text.strip() == ''.join((LEAK + TALE)[:2]).strip(), 'nor when it is cut short', b.text)

def leak_stopped(pack, d):  # what is stopped is not asked for once more, and stays as far as it got
    with Server(program, pack, d, '--search', 'https://127.0.0.1:1/') as s:
        for second in (False, True):
            shown = ''; cuts = lines = 0; id = ''
            for e in s.events('', '海辺の町の短い物語を書いて', max_tokens=9000, effort='off', search=True):
                id = e.get('id') or id
                if e['type'] == 'cut': cuts += 1; shown = shown[:len(shown) - len(e['text'])]; lines = 0
                if e['type'] == 'text': shown += e['delta']; lines += 1
                if lines == 3 and cuts == second: s.stop(id)
            m = s.get('/api/chats/' + id)['messages'][-1]; check(e['type'] == 'done' and e['stopped'] and cuts == second and shown == m['text'] and shown.startswith(LEAK[0]) and len(shown) < len(''.join(LONG)), 'stopped while it writes %s' % ('once more' if second else 'the search'), [e, cuts, shown[-60:], m['text'][-60:]]); idle(s)

def speech(lines, same, plain, d):  # only how they speak is blamed: only the lines of speech are written
    if 'kLinesAlone = true' not in open(os.path.join(os.path.dirname(os.path.abspath(__file__)), '../src/request.h'), encoding='utf-8').read(): return
    for pack, tries in (lines, 1), (same, 2), (plain, 3):
        with Server(program, pack, os.path.join(d, str(tries))) as s:
            n = dict(effort='off', max_tokens=1000); a = s.say('', '猫の短い物語を書いて', **n); b = s.say(a.id, '口調がおかしい', **n); m = s.get('/api/chats/' + a.id)['messages'][-1]
            new = a.text.replace('「Ja, Frau Meier.」', '「J」a, Frau Koch.」') if tries == 1 else a.text; shown = b.text
            for x in b.all('cut'): shown = shown.replace(x['text'], '', 1)
            if tries == 2: check(not b.all('cut') and shown == m['text'] and '例に' in shown and not b.done['stopped'], 'what did not change is not given out as new', [shown, m]); new = shown
            check(len(a.text) > 300 and shown == m['text'] == new and not b.done['stopped'] and not b.done['more'], 'the story comes back whole with %d tries' % tries, [a.text, b.text, m])
            check(b.done['tokens'] == tries * a.done['tokens'], 'asked %d times' % tries, [a.done, b.done]); c = s.say(a.id, '口調がおかしい', effort='off', max_tokens=5); tries != 1 or check(c.text == new, 'cut short the story stays', c.text)
            if tries < 3: r = s.say(a.id, '前の版に戻して', **n); check(r.text == a.text and r.done['tokens'] == 0, 'the version before is there word for word', r.text)
            idle(s); e = s.say(a.id, 'x', **n); check(e.text.strip() == a.text.strip(), 'and the conversation goes on', e.text)

def by_scenes(pack, circles, d):  # a story with people laid down: this model always falls into the same sentence, but each scene comes, and the story has an end
    with Server(program, pack, d) as s:
        n = dict(effort='off', max_tokens=3000); a = s.say('', '物語を1000字で書いて。\n猫 一人称は「俺」\n犬 一人称は「僕」', **n); m = s.get('/api/chats/' + a.id)['messages'][-1]; shown = ''
        for e in a.events:
            if e['type'] == 'text': shown += e['delta']
            if e['type'] == 'cut': assert shown.endswith(e['text']), [shown, e]; shown = shown[:len(shown) - len(e['text'])]
        l = [e for e in a.events if e['type'] == 'scene']; check([e['scene'] for e in l] == list(range(1, 6)) and all(e['scenes'] == 5 for e in l), 'a story is written by scenes', l)
        check(shown == m['text'] and '【' not in shown and not a.done['stopped'] and not a.done['more'], 'nobody sees the sheets, and it ends', [shown, m, a.done]); b = s.say(a.id, 'x', effort='off', max_tokens=30); check(b.done['tokens'] == 30, 'the conversation goes on', b.done)

def versions(pack, d):  # an earlier version of a story comes back as it was
    told = '灯台守の美咲は、毎晩ひとりで階段をのぼった。\n\n「今夜は荒れるね」とゲンが言った。\n\n「灯りを見てくる」\n\n「気をつけて」\n\n' + '波の音が高くなり、美咲は船のために灯りを大きくした。' * 12
    note = lambda what, name, text: {'id': name, 'action': what, 'file': name + '.md', 'state': 'made', 'call': f'{what}\n{name}\n\n{text}'}; says = lambda text, *l, **more: {'role': 'assistant', 'think': '', 'text': text, 'changes': list(l), **more}; asks = lambda text: {'role': 'user', 'text': text}
    kept = [asks('灯台の物語を書いて、「灯台の話」に入れて。人物は「灯台の人たち」、掃除の予定は「掃除」に'), says('「灯台の話」「灯台の人たち」「掃除」の三つのノートを作成しました。', note('create', '灯台の話', told), note('create', '灯台の人たち', '- 美咲: 灯台守'), note('create', '掃除', '- 月曜: 階段'), rejected=True),
            asks('従妹のリナのノートの終わりに「2月に会う約束をした」と一行書き足して'), says('「灯台の人たち」の最後に「従妹のリナとは、2月に会う約束をした。」と一行書き足しました。\n\nなお、このノートに登場するリナは灯台の少女で、別のリナのことなら、その人のノートに書いた方がよいですが、どちらに入れますか。' + 'ほかのノートは、そのままにしてあります。' * 3, note('append', '灯台の人たち', '従妹のリナとは、2月に会う約束をした。')),
            asks('最初から書き直して'), says('嵐の夜、灯台は眠っていた。' * 40)]
    os.makedirs(os.path.join(d, '7-7')); json.dump({'id': '7-7', 'title': '灯台', 'updated': 1, 'messages': kept}, open(os.path.join(d, '7-7', 'chat.json'), 'w'))
    with Server(program, pack, d) as s:
        s.me = json.loads(s.ask('POST', '/api/enter', {'code': re.search(r'#code=(\w+)', s.words())[1]})[1])['secret']; r = s.say('7-7', '前の版に戻して', max_tokens=20, effort='off'); check(r.text == told and r.done['tokens'] == 0, 'a story that stands in a note comes back, not what was said about notes since', [r.text, r.done])
        n = dict(temperature=1, max_tokens=60, effort='off'); of = lambda id: s.get('/api/chats/' + id)['messages']; back = lambda id, q='前の版に戻して': s.say(id, q, **n)
        def tell(id, q):  # the model is made of chance and often says nothing: then the same question once more
            a = s.say(id, q, seed=1, **n); seed = 1
            while not a.text.strip() and seed < 60: seed += 1; a = Answer(list(s.listen('/api/send', {'chat': a.id or id, 'again': True, 'options': {**n, 'seed': seed}})))
            if not a.text.strip(): raise RuntimeError('no story')
            a.id = id or s.get('/api/chats')[0]['id']; return a
        a = tell('', '猫の短い物語を書いて'); id = a.id; none = back(id); check(none.done['read_tokens'] > 0, 'without an earlier version the model answers', none.done)
        a = tell('', '猫の短い物語を書いて'); id = a.id; b = tell(id, '書き直して'); c = tell(id, '最初から書き直して'); r = back(id, 'やっぱり前の版に戻して'); m = of(id)
        check(len({a.text, b.text, c.text}) == 3 and r.text == m[-1]['text'] == b.text and r.done['tokens'] == r.done['read_tokens'] == 0 and not r.done['stopped'], 'the version before comes back word for word, without the model', [a.text, b.text, c.text, r.text, r.done])
        check([i for i, x in enumerate(m) if x['role'] == 'assistant' and not x.get('rejected')] == [len(m) - 1], 'and is the only one that counts', m); g = s.say(id, '続きを書いて', seed=4, **n); check(g.done['read_tokens'] > 20 and not of(id)[len(m) - 1].get('rejected'), 'the story goes on from it', g.done)
        a = tell('', '猫の短い物語を書いて'); id = a.id; b = tell(id, '書き直して'); c = tell(id, '最初から書き直して'); two = [back(id).text, back(id).text]; check(two == [b.text, a.text], 'asked for twice it is the one before that', [two, b.text, a.text])
        y = tell('', '猫の短い物語を書いて'); x = y.id; z = tell(x, '続きを書いて'); tell(x, '書き直して'); r = back(x); both = y.text + '\n\n' + z.text; check(r.text == both and r.done['read_tokens'] == 0, 'one that was told in parts comes back with all of them', [r.text, both])
        tell(x, '書き直して'); check(back(x).text == both, 'and once more', [m['text'] for m in of(x)])
        e = tell(id, '書き直して'); s.end(); s.start(); check(back(id).text == a.text and back(id, '最初の版に戻して').text == a.text and e.text != a.text, 'after one more it is the one that was there, also when the program was ended', of(id))

with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as d:
    sub = lambda x: os.path.join(d, x); talks, circles, scenes, lines, same, plains, claimed, planned, leaky, leaked, long, tiny, llama = at_once([lambda: make(program, d, 'talks', 'qwen4exp', SCRIPT), lambda: make(program, d, 'circles', 'qwen4exp', ROUND), lambda: make(program, d, 'scenes', 'qwen4exp', SCENE), lambda: make(program, d, 'lines', 'qwen4exp', LINES), lambda: make(program, d, 'same', 'qwen4exp', SAME), lambda: make(program, d, 'plains', 'qwen4exp', PLAIN), lambda: make(program, d, 'claims', 'qwen4exp', CLAIM), lambda: make(program, d, 'planned', 'qwen4exp', PLANNED), lambda: make(program, d, 'leaky', 'qwen4exp', LEAKS), lambda: make(program, d, 'leaked', 'qwen4exp', LEAKED), lambda: make(program, d, 'long', 'qwen4exp', chain(*LONG)), lambda: make(program, d, 'tiny', 'qwen4exp'), lambda: make(program, d, 'llama', 'llama')]); eyes = sub('eyes.gguf'); subprocess.run([sys.executable, os.path.join(os.path.dirname(os.path.abspath(__file__)), 'tiny', 'make_tiny_vision.py'), eyes], check=True)
    def part(what, f, *a):
        try: f(*a)
        except Exception as e: check(False, what, [repr(e), [x.lineno for x in traceback.extract_tb(e.__traceback__)]])
    for _ in at_once([lambda: part('requests', requests, talks, sub('a')), lambda: part('turns', turns, circles, sub('turns')), lambda: part('versions', versions, tiny, sub('versions')), lambda: part('by scenes', by_scenes, scenes, circles, sub('by-scenes')), lambda: part('scene', scene, scenes, sub('scene')), lambda: part('speech', speech, lines, same, plains, sub('speech')), lambda: part('claims', claims, claimed, sub('claimed')), lambda: part('plans', plans, planned, sub('plans')), lambda: part('leaks', leaks, leaky, leaked, sub('leaks')), lambda: part('leak stopped', leak_stopped, long, sub('leak-stopped')), lambda: part('control', control, talks, sub('b')), lambda: part('renewed', renewed, talks, sub('renewed')), lambda: part('clash', clash, talks, sub('clash')), lambda: part('unreadable', unreadable, talks, sub('unreadable')), lambda: part('limited', limited, tiny, sub('limited')), lambda: part('starts', starts, tiny, sub('starts')), lambda: part('owners', owners, talks, sub('d')), lambda: part('relay', relay, talks, eyes, sub('f')), lambda: part('plain', plain, talks, sub('g')), lambda: part('pictures', pictures, talks, sub('p')), lambda: part('sides', sides, talks, eyes, sub('s')),
        lambda: part('qwen4exp', memory, 'qwen4exp', tiny, sub('c')), lambda: part('llama', memory, 'llama', llama, sub('e')), lambda: part('early', early, 'early qwen4exp', tiny, sub('h')), lambda: part('early', early, 'early llama', llama, sub('i')), lambda: part('puts off', puts_off, llama, sub('off'))]): pass
sys.exit(check.bad != 0)
