# stress.py PORT SECONDS THREADS : everything a page or a bad connection can do to the server, at the same time
import json, random, re, socket, struct, sys, threading, time, urllib.request
port, secs, k = int(sys.argv[1]), float(sys.argv[2]), int(sys.argv[3]); end = time.time() + secs; count = {}; chats = ['']; lock = threading.Lock()
def note(x):
    with lock: count[x] = count.get(x, 0) + 1
def raw(data, wait=0, read=0, reset=False, close=True):
    s = socket.create_connection(('127.0.0.1', port), 10)
    try:
        s.settimeout(30); s.sendall(data); 
        if wait: time.sleep(wait)
        got = b''
        while read and len(got) < read:
            b = s.recv(65536)
            if not b: break
            got += b
        if reset: s.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack('ii', 1, 0))
        return got
    finally: s.close()
def post(path, body): b = body if isinstance(body, bytes) else json.dumps(body).encode(); return f'POST {path} HTTP/1.1\r\nHost: 127.0.0.1:{port}\r\nContent-Type: application/json\r\nContent-Length: {len(b)}\r\n\r\n'.encode() + b
def get(path): return f'GET {path} HTTP/1.1\r\nHost: 127.0.0.1:{port}\r\n\r\n'.encode()
def worker(n):
    r = random.Random(n)
    while time.time() < end:
        c = r.choice(chats) if len(chats) > 5 or r.random() < 0.5 else ''; o = {'temperature': r.choice([0, 1, 0.7]), 'max_tokens': r.choice([1, 5, 40, 400]), 'top_k': r.choice([0, 1, 20, 1000]), 'seed': r.randrange(-5, 1 << 40), 'search': r.random() < 0.15}
        try:
            what = r.randrange(12)
            if what < 4: a = raw(post('/api/send', {'chat': c, 'text': ' '.join('w%d' % r.randrange(999) for _ in range(r.choice([1, 20, 200]))), 'again': r.random() < 0.2, 'options': o}), read=1 << 30); m = re.search(rb'"id":"([0-9-]+)"', a); m and m[1].decode() not in chats and chats.append(m[1].decode()); note('send ' + ('done' if b'"done"' in a else 'busy' if b'busy' in a else 'error' if b'error' in a else 'other')); 
            elif what == 4: raw(post('/api/send', {'chat': c, 'text': 'x y z', 'options': o}), wait=r.random() * 0.3, reset=r.random() < 0.5); note('send lost')
            elif what == 5: raw(post('/api/send', {'chat': c, 'text': 'x y z', 'options': o}), read=300, reset=True); note('send broken off')
            elif what == 6: raw(post('/api/stop', {'chat': r.choice([c, ''])}), read=1 << 20); note('stop')
            elif what == 7 and r.random() < 0.3: a = raw(f'DELETE /api/chats/{c} HTTP/1.1\r\nHost: 127.0.0.1:{port}\r\n\r\n'.encode(), read=1 << 20); note('delete ' + a[9:12].decode()); c in chats and c and chats.remove(c)
            elif what == 8: a = raw(get(r.choice(['/api/chats', '/api/status', '/api/chats/' + c, '/api/chats/' + c + '/live', '/api/load', '/api/load/3', '/monitor', '/', '/x', '/api/chats/../../etc', '/api/chats/%00', '/api/chats/'])), read=1 << 30); note('get ' + a[9:12].decode())
            elif what == 9: raw(post('/api/send', {'chat': c, 'text': 'x' * 1000})[:r.randrange(1200)], wait=r.random() * 0.2, reset=r.random() < 0.5); note('half a request')
            elif what == 10: raw(bytes(r.randrange(256) for _ in range(r.randrange(300))), wait=0.02); note('noise')
            else: a = raw(post(r.choice(['/api/send', '/api/stop', '/api/x']), r.choice([b'', b'{', b'[]', b'{"chat":5}', b'null', b'{"chat":"c1","options":[],"text":7}', b'{"chat":"c1","options":{"temperature":"x","seed":1e300,"max_tokens":-1e300,"top_k":1e300,"top_p":-1},"text":"a"}', b'[' * 5000])), read=1 << 30); note('odd ' + a[9:12].decode())
        except (OSError, ConnectionError) as e: note('E ' + type(e).__name__)
ts = [threading.Thread(target=worker, args=(i,)) for i in range(k)]; [t.start() for t in ts]; [t.join() for t in ts]
print(count)
for _ in range(100):
    a = raw(get('/api/status'), read=1 << 20)
    for c in json.loads(a.split(b'\r\n\r\n', 1)[1]).get('waiting', []) + ['']: raw(post('/api/stop', {'chat': c}), read=1 << 20)
    if b'"busy":false' in a.replace(b' ', b''): break
    time.sleep(0.5)
print(a[-300:]); a = raw(post('/api/send', {'text': 'hello', 'options': {'max_tokens': 5}}), read=1 << 30); print('last:', b'"done"' in a)
