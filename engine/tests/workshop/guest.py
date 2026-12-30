"""The guest of the small PC (engine/machine) from the outside, without the host side of the program: the protocol, the limits, the names.
guest.py KERNEL DISK PROGRAM...   PROGRAM: such as `modelkaizo machine`; DISK: disk.img as test_workshop leaves it."""
import base64, hashlib, os, queue, socket, struct, subprocess, sys, threading, time, re


class Guest:
    def __init__(self, kernel, disk, program, memory=256, reach=None):
        """reach(name, port): a connected socket or None"""
        self.reach = reach; self.lines = {}; self.credit = {}; self.to = {}; self.lock = threading.Lock(); self.came = queue.Queue(); self.from_ = time.time()
        self.p = subprocess.Popen([*program, '--kernel', kernel, '--disk', disk, '--memory', str(memory), '--append', 'console=hvc0 quiet panic=-1'], stdin=subprocess.PIPE, stdout=subprocess.PIPE); threading.Thread(target=self.hear, daemon=True).start()
        kind, body = self.next(60); assert kind == 'H', (kind, body); self.up = time.time() - self.from_

    def hear(self):
        while len(h := self.p.stdout.read(5)) == 5: self.came.put((chr(h[0]), self.p.stdout.read(struct.unpack('<I', h[1:])[0])))
        self.came.put(None)

    def next(self, wait):
        try: f = self.came.get(timeout=wait)
        except queue.Empty: raise AssertionError('nothing came')
        assert f, 'the machine is gone'; return f

    def send(self, kind, body=b''):
        b = kind.encode() + struct.pack('<I', len(body)) + body
        with self.lock: self.p.stdin.write(b); self.p.stdin.flush()

    def serve(self, id, name, port):
        c = self.reach and self.reach(name, port)
        if c: self.lines[id] = c; self.credit[id] = 256 << 10; self.to[id] = queue.Queue()  # before the answer: the guest may be quick
        self.send('Y', struct.pack('<IB', id, bool(c)))
        if not c: return
        def there():
            while (b := self.to[id].get()) is not None: c.sendall(b); self.send('W', struct.pack('<II', id, len(b)))
            c.shutdown(socket.SHUT_WR)
        def back():
            while True:
                while id in self.lines and self.credit[id] <= 0: time.sleep(0.001)
                try: b = c.recv(32768)
                except OSError: return
                if not b: self.send('X', struct.pack('<I', id)); return
                self.credit[id] -= len(b); self.send('B', struct.pack('<I', id) + b)
        for f in there, back: threading.Thread(target=f, daemon=True).start()

    def run(self, command, files={}, seconds=30, input=b'', memory=200, rows=0, columns=0, net=None, root=0, during=None, kept={}, show=False):
        """-> dict(code, late, cut, memory, ms, out, err, files, gone)"""
        for k, v in files.items(): self.send('F', k.encode() + b'\0' + v)
        for k, v in kept.items(): self.send('f', k.encode() + b'\0' + v)
        self.send('R', f'{seconds} {memory} {int(time.time() * 1000)} {rows} {columns} {root} {int(net is not None)}{"".join(" " + str(p) for p in net or [])}\n{command}'.encode())
        if input is not None and not rows:
            for i in range(0, len(input), 65536): self.send('I', input[i:i + 65536])
            self.send('C')
        r = dict(out=b'', err=b'', files={}, gone=[], asked=[])
        if during: threading.Thread(target=during, args=(self,), daemon=True).start()
        while True:
            kind, b = self.next(seconds + 60); id = struct.unpack('<I', b[:4])[0] if kind in 'UBXZW' else 0
            if kind == 'O': r['out'] += b
            elif kind == 'E': r['err'] += b
            elif kind == 'M': n, d = b.split(b'\0', 1); r['files'][n.decode()] = d
            elif kind == 'G': r['gone'].append(b.decode())
            elif kind == 'U': r['asked'].append((b[6:].decode(), struct.unpack('<H', b[4:6])[0])); threading.Thread(target=self.serve, args=(id, *r['asked'][-1]), daemon=True).start()
            elif kind == 'B': self.to[id].put(b[4:])
            elif kind == 'X': self.to[id].put(None)
            elif kind == 'Z': id in self.lines and self.lines.pop(id).close()
            elif kind == 'W': self.credit[id] += struct.unpack('<I', b[4:8])[0]
            elif kind == 'D':
                r.update(zip(('code', 'late', 'cut', 'memory', 'ms'), map(int, b.split()))); return r
            if show and kind in 'OE': sys.stdout.write(b.decode(errors='replace')); sys.stdout.flush()

    def close(self): self.p.kill(); self.p.wait()


bad = 0
def check(what, good, more=''):
    global bad; bad += not good; print('ok    ' if good else 'WRONG ', what, '' if good else more, flush=True)


if __name__ == '__main__':
    KERNEL, DISK, *PROGRAM = sys.argv[1:]

    class Echo:  # what the names lead to: a server here that sends everything back
        def __init__(self):
            self.s = socket.create_server(('127.0.0.1', 0)); threading.Thread(target=self.go, daemon=True).start()
        def go(self):
            while True: threading.Thread(target=self.one, args=(self.s.accept()[0],), daemon=True).start()
        def one(self, c):
            while b := c.recv(65536): c.sendall(b)
            c.close()
    echo = Echo(); g = Guest(KERNEL, DISK, PROGRAM, reach=lambda n, p: socket.create_connection(echo.s.getsockname()) if n == 'good.test' else None); check(f'up after {g.up:.2f} s', g.up < 10)
    r = g.run('echo out; echo err >&2; cat; exit 3', input='日本語\n'.encode()); check('output, errors, input and the code', (r['out'], r['err'], r['code'], r['late']) == ('out\n日本語\n'.encode(), b'err\n', 3, 0), r)
    r = g.run('cat a/b.txt; echo new > a/b.txt; echo x > c; rm d; ln -s /etc/passwd l; mkfifo p; cat same', {'/work/a/b.txt': b'old\n', '/work/d': b'', '/work/same': b'same'})
    check('files: changed, new, gone; no links, nothing that did not change', r['out'] == b'old\nsame' and r['files'] == {'/work/a/b.txt': b'new\n', '/work/c': b'x\n'} and r['gone'] == ['/work/d'], r)
    r = g.run('ls -A /work /folder /home/user /tmp /var/tmp /dev/shm | grep -v :$'); check('nothing is left for the next run', not r['out'].strip(), r)
    r = g.run('ls /work /folder; echo $?', {'/work/../etc/x': b'1', '/etc/y': b'1', '/work/./z': b'1', '/work//q': b'1', '/folder/../w': b'1'}); check('no file outside', r['out'] == b'/folder:\n\n/work:\n0\n', r)
    r = g.run('cat /folder/x; echo 2 > /folder/x; echo 3 > /folder/y; rm -f /folder/x; ls /folder', kept={'/folder/x': b'1\n'}); check('a folder only to be read', r['out'] == b'1\nx\n' and not r['files'] and not r['gone'], r)
    r = g.run('echo 2 > /folder/x', {'/folder/x': b'1\n'}); check('a folder to be written to', r['files'] == {'/folder/x': b'2\n'}, r)
    r = g.run('id -u; cat /dev/vda; cat /dev/vport*; echo x > /etc/x; su -c id; mount -t tmpfs t /mnt; kill -9 1; reboot -f; echo still', input=b''); check('no rights', r['out'] == b'1000\nstill\n', r)
    r = g.run('sleep 100', seconds=1); check('its time is over', r['late'] == 1 and r['code'] == 137 and r['ms'] < 1500, r)
    r = g.run('echo a; setsid sleep 100 & sleep 0.1; exit 0', seconds=5); check('what it leaves behind does not hold it up', r['code'] == 0 and r['ms'] < 1000 and r['out'] == b'a\n', r)
    r = g.run('trap "" TERM INT; while :; do :; done', during=lambda g: (time.sleep(0.5), g.send('K'))); check('stopped', r['code'] == 137 and not r['late'] and r['ms'] < 3000, r)
    r = g.run('ps | grep -c "[s]leep"'); check('no process of an earlier run', r['out'] == b'0\n', r)
    r = g.run('b() { b | b & }; b; sleep 100', seconds=3); check('a fork bomb', r['late'] or r['code'], r)
    r = g.run('python3 -c "x = bytearray(10**9)"', memory=100); check('more memory than there is: an error', r['code'] == 1 and b'MemoryError' in r['err'] or r['memory'], r)
    r = g.run('python3 -c "x = []\nwhile 1: x.append(bytes(range(256)) * 4096)"', memory=100); check('memory without an end', r['code'] and (r['memory'] or b'MemoryError' in r['err']), r)
    r = g.run('dd if=/dev/zero of=/tmp/x bs=1M; dd if=/dev/zero of=/work/x bs=1M', memory=100); check('files without an end', r['cut'] or r['memory'] or b'No space' in r['err'], r)
    r = g.run('for i in $(seq 1 6); do head -c 12000000 /dev/zero > $i; done; head -c 17000000 /dev/zero > big'); check('files beyond the limits stay behind, and that is said', r['cut'] == 1 and len(r['files']) == 5, (r['cut'], list(r['files'])))
    r = g.run('for i in 1 2 3; do :; done; echo fine'); check('all is well after that', r['out'] == b'fine\n' and r['code'] == 0, r)
    r = g.run('head -c 5000000 /dev/urandom | tee x | md5sum; md5sum < x', input=None); check('5 MB of output of its own', r['out'].split()[0] == r['out'].split()[2] and len(r['files']['/work/x']) == 5000000, r['out'])
    big = os.urandom(3000000); r = g.run('md5sum', input=big); check('3 MB of input', r['out'].split()[0].decode() == hashlib.md5(big).hexdigest(), r['out'])
    r = g.run('tty; stty size; read x; echo "[$x]"; stty size; cat', rows=24, columns=80, during=lambda g: (time.sleep(0.5), g.send('T', b'30 100'), g.send('I', b'hi\n'), time.sleep(0.3), g.send('I', b'\x04')))
    check('a terminal', r['out'].replace(b'\r', b'') == b'/dev/pts/0\n24 80\nhi\n[hi]\n30 100\n' and r['code'] == 0, r)
    r = g.run('sleep 100', rows=24, columns=80, during=lambda g: (time.sleep(0.5), g.send('I', b'\x03'))); check('Ctrl+C in it', r['code'] == 130, r)
    for language, command, files in [('Python', 'python3 a.py', {'a.py': b'import sqlite3, json, hashlib; print(sum(range(10)), "\xe6\x97\xa5")'}), ('JavaScript', 'qjs a.js', {'a.js': b'console.log([1,2,3].map(x => x * 15).join())'}), ('C', 'tcc -o a a.c && ./a && tcc -run a.c', {'a.c': b'#include <stdio.h>\nint main(void) { printf("%d\\n", 45); return 0; }'}), ('SQL', "sqlite3 :memory: 'select 45'", {}), ('a script', './a.sh', {'a.sh': b'#!/bin/sh\necho 45'}), ('make', 'make -s', {'Makefile': b'all:\n\techo 45'})]:
        r = g.run(command, {'/work/' + k: v for k, v in files.items()}); check(f'{language}, {r["ms"]} ms', b'45' in r['out'] and r['code'] == 0, r)
    r = g.run('gcc -Wall -Wextra -O2 -std=c11 a.c -o a -lm && ./a; python -c "print(2)"; node a.js 7; pytest -q t; echo $?; pytest -q u > /dev/null; echo $?; pip install x || echo no; gcc -fsanitize=address a.c', {
        '/work/a.c': b'#include <math.h>\n#include <stdio.h>\nint main(int c, char **v) { printf("%g\\n", sqrt(c)); return 0; }\n', '/work/a.js': b'setTimeout(() => console.log(process.argv[2]), 1); console.error("e")',
        '/work/t/test_a.py': b'import pytest\n@pytest.mark.parametrize("a", [1, 2])\ndef test_a(a): assert a', '/work/u/test_b.py': b'def test_b(): assert 0'})
    check(f'what is typed out of habit, {r["ms"]} ms', re.fullmatch(rb'1\n2\n7\n\.\..*\n2 passed.*\n0\n1\nno\n', r['out'], re.S) and r['err'].startswith(b'e\n') and b'the settings' in r['err'] and b'checks nothing' in r['err'], r)
    r = g.run('gcc -o a a.c && base64 a', {'/work/a.c': b'int main(void) { return 7; }\n'}); r = g.run('./a', {'/work/a': base64.b64decode(r['out'])}); check('a program that was built in the run before', r['code'] == 7, r)
    r = g.run("date +%s"); check('the time of day', abs(int(r['out']) - time.time()) < 5, r)
    ask = 'import socket\nfor h, p in [("good.test", 443), ("good.test", 8080), ("bad.test", 80), ("1.1.1.1", 80), ("10.0.2.2", 80), ("localhost", 5000)]:\n    try:\n        s = socket.create_connection((h, p), 3); s.sendall(b"ping"); print(h, p, s.recv(9))\n    except OSError as e: print(h, p, "no")\n'.encode()
    r = g.run('python3 a.py', {'/work/a.py': ask}); check('no network', r['out'].count(b'no\n') == 6 and not r['asked'], r)
    r = g.run('python3 a.py', {'/work/a.py': ask}, net=[8080]); check('the network by names only', r['out'].replace(b"80 b''", b'80 no') == b"good.test 443 b'ping'\ngood.test 8080 b'ping'\nbad.test 80 no\n1.1.1.1 80 no\n10.0.2.2 80 no\nlocalhost 5000 no\n" and r['asked'] == [('good.test', 443), ('good.test', 8080), ('bad.test', 80)], r)
    much = b'import socket, threading, hashlib, os\ns = socket.create_connection(("good.test", 80)); d = os.urandom(3000000); threading.Thread(target=lambda: (s.sendall(d), s.shutdown(1))).start(); b = b""\nwhile x := s.recv(65536): b += x\nprint(b == d)'
    r = g.run('python3 a.py', {'/work/a.py': much}, net=[]); check(f'3 MB there and back, {r["ms"]} ms', r['out'] == b'True\n', r)
    r = g.run('echo end'); check('and it still runs', r['out'] == b'end\n'); g.close(); sys.exit(bad > 0)
