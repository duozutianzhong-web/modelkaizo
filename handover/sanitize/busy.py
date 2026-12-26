# busy.py PORT N THREADS : sends one after another while others ask for the status; how often is it refused?
import json, sys, threading, urllib.request
port, n, k = map(int, sys.argv[1:4]); over = False; asked = [0] * k
def get(i):
    while not over: urllib.request.urlopen(f'http://127.0.0.1:{port}/api/status').read(); asked[i] += 1
t = [threading.Thread(target=get, args=(i,)) for i in range(k)]; [x.start() for x in t]; refused = 0
for i in range(n):
    q = urllib.request.Request(f'http://127.0.0.1:{port}/api/send', json.dumps({'text': 'a', 'options': {'temperature': 0, 'max_tokens': 1}}).encode(), {'Content-Type': 'application/json'})
    refused += 'まだ前の' in urllib.request.urlopen(q).read().decode()
over = True; [x.join() for x in t]; print('sent', n, 'refused', refused, 'status calls', sum(asked))
