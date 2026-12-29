"""The kernel and the init of the small PC (engine/machine) in QEMU: the protocol, the limits, the names. guest.py KERNEL [DISK] tests; DISK is what
`guest.py KERNEL DISK make` made. Without DISK only what needs none. Exit code 77: no qemu-system-riscv64 here."""
import os, select, shutil, socket, struct, subprocess, sys, tempfile, threading, time


class Guest:
    def __init__(self, kernel, disks=(), memory=256, reach=None, out=None):
        """reach(name, port): a connected socket or None"""
        self.dir = tempfile.mkdtemp(); at = self.dir + '/port'; self.reach = reach; self.lines = {}; self.credit = {}; self.lock = threading.Lock(); self.came = b''
        s = socket.socket(socket.AF_UNIX); s.bind(at); s.listen(1)
        a = ['qemu-system-riscv64', '-M', 'virt', '-m', str(memory), '-display', 'none', '-no-reboot', '-serial', 'none', '-monitor', 'none', '-kernel', kernel, '-append', 'console=hvc0 panic=-1', '-global', 'virtio-mmio.force-legacy=false',
             '-device', 'virtio-serial-device', '-chardev', 'stdio,id=c,signal=off', '-device', 'virtconsole,chardev=c', '-chardev', f'socket,path={at},id=p', '-device', 'virtserialport,chardev=p,name=modelkaizo', '-device', 'virtio-rng-device']
        # QEMU puts the devices from the last place to the first, and the kernel names them in the order of the places
        for i, d in reversed(list(enumerate([*disks, *([out] if out else [])]))): a += ['-drive', f'file={d},format=raw,if=none,id=d{i},readonly={"off" if d == out else "on"}', '-device', f'virtio-blk-device,drive=d{i}']
        self.from_ = time.time(); self.p = subprocess.Popen(a, stdin=subprocess.DEVNULL); s.settimeout(20); self.s = s.accept()[0]
        kind, body = self.next(60); assert kind == 'H', (kind, body); self.up = time.time() - self.from_

    def send(self, kind, body=b''):
        with self.lock: self.s.sendall(kind.encode() + struct.pack('<I', len(body)) + body)

    def next(self, wait):
        until = time.time() + wait
        while len(self.came) < 5 or len(self.came) < 5 + struct.unpack('<I', self.came[1:5])[0]:
            left = until - time.time(); assert left > 0, 'nothing came'
            if select.select([self.s], [], [], left)[0]:
                b = self.s.recv(1 << 20); assert b, 'the machine is gone'; self.came += b
        n = 5 + struct.unpack('<I', self.came[1:5])[0]; f = chr(self.came[0]), self.came[5:n]; self.came = self.came[n:]; return f

    def serve(self, id, name, port):
        c = self.reach and self.reach(name, port); self.send('Y', struct.pack('<IB', id, bool(c)))
        if not c: return
        self.lines[id] = c; self.credit[id] = threading.Semaphore(8)
        def pump():
            while True:
                self.credit[id].acquire(); 
                try: b = c.recv(32768)
                except OSError: return
                if not b: self.send('X', struct.pack('<I', id)); return
                self.send('B', struct.pack('<I', id) + b)
        threading.Thread(target=pump, daemon=True).start()

    def run(self, command, files={}, seconds=30, input=b'', memory=200, rows=0, columns=0, net=None, root=0, during=None, kept={}, show=False):
        """-> dict(code, late, cut, memory, ms, out, err, files, gone)"""
        for k, v in files.items(): self.send('F', k.encode() + b'\0' + v)
        for k, v in kept.items(): self.send('f', k.encode() + b'\0' + v)
        self.send('R', f'{seconds} {memory} {int(time.time() * 1000)} {rows} {columns} {root} {int(net is not None)}{"".join(" " + str(p) for p in net or [])}\n{command}'.encode())
        if input is not None and not rows:
            for i in range(0, len(input), 65536): self.send('I', input[i:i + 65536])
            self.send('C')
        r = dict(out=b'', err=b'', files={}, gone=[], asked=[]); taken = {}
        if during: threading.Thread(target=during, args=(self,), daemon=True).start()
        while True:
            kind, b = self.next(seconds + 60); id = struct.unpack('<I', b[:4])[0] if kind in 'UBXZW' else 0
            if kind == 'O': r['out'] += b
            elif kind == 'E': r['err'] += b
            elif kind == 'M': n, d = b.split(b'\0', 1); r['files'][n.decode()] = d
            elif kind == 'G': r['gone'].append(b.decode())
            elif kind == 'U': r['asked'].append((b[6:].decode(), struct.unpack('<H', b[4:6])[0])); threading.Thread(target=self.serve, args=(id, *r['asked'][-1]), daemon=True).start()
            elif kind == 'B': self.lines[id].sendall(b[4:]); self.send('W', struct.pack('<II', id, len(b) - 4))
            elif kind == 'X': self.lines[id].shutdown(socket.SHUT_WR)
            elif kind == 'Z': id in self.lines and self.lines.pop(id).close()
            elif kind == 'W':
                taken[id] = taken.get(id, 0) + struct.unpack('<I', b[4:8])[0]
                while taken[id] >= 32768 or (taken[id] and self.credit[id]._value < 1): taken[id] -= 32768; self.credit[id].release()
            elif kind == 'D':
                r.update(zip(('code', 'late', 'cut', 'memory', 'ms'), map(int, b.split()))); return r
            if show and kind in 'OE': sys.stdout.write(b.decode(errors='replace')); sys.stdout.flush()

    def close(self): self.p.kill(); self.p.wait(); self.s.close(); shutil.rmtree(self.dir, ignore_errors=True)


bad = 0
def check(what, good, more=''):
    global bad; bad += not good; print('ok    ' if good else 'WRONG ', what, '' if good else more, flush=True)


if __name__ == '__main__':
    if not shutil.which('qemu-system-riscv64'): print('no qemu-system-riscv64 here'); sys.exit(77)
    g = Guest(sys.argv[1], sys.argv[2:3]); print(f'up after {g.up:.2f} s'); r = g.run('echo hello; id; ls -la / /work; cat /proc/mounts; free; ls /sys/fs/cgroup'); print(r['out'].decode(), r['err'].decode(), r); g.close()
