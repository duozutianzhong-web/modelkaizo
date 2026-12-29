"""Stands for `modelkaizo machine` where that is to be compared: the same command line and the same frames on its input and output, but QEMU. Keeps no state: --load ends at
once, and what --save gets is only a sign."""
import ctypes, os, socket, struct, subprocess, sys, tempfile, threading

a = sys.argv[1:]; o = dict(zip(a[::2], a[1::2])); out = sys.stdout.buffer; lock = threading.Lock()
def tell(kind, b=b''):
    with lock: out.write(kind + struct.pack('<I', len(b)) + b); out.flush()
if '--load' in o: tell(b'E', b'no states here'); sys.exit(1)
at = tempfile.mkdtemp(); s = socket.socket(socket.AF_UNIX); s.bind(at + '/p'); s.listen(1)
line = ['qemu-system-riscv64', '-M', 'virt', '-m', o['--ram'], '-display', 'none', '-no-reboot', '-serial', 'none', '-monitor', 'none', '-kernel', o['--kernel'], '-append', o['--words'], '-global', 'virtio-mmio.force-legacy=false',
        '-device', 'virtio-serial-device', '-chardev', 'file,id=c,path=/dev/stderr', '-device', 'virtconsole,chardev=c', '-chardev', f'socket,id=p,path={at}/p', '-device', 'virtserialport,chardev=p,name=modelkaizo', '-device', 'virtio-rng-device']
if '--disk' in o: line += ['-drive', f'file={o["--disk"]},format=raw,if=none,id=d,readonly={"off" if o.get("--disk-write") == "1" else "on"}', '-device', 'virtio-blk-device,drive=d']
q = subprocess.Popen(line, stdin=subprocess.DEVNULL, preexec_fn=lambda: ctypes.CDLL(None).prctl(1, 9))  # which ends with this one; p = s.accept()[0]; os.unlink(at + '/p'); os.rmdir(at); tell(b'R')
def back():
    while b := p.recv(65536): tell(b'C', b'\1' + b)
    tell(b'E', b'off'); os._exit(0)
threading.Thread(target=back, daemon=True).start(); inp = sys.stdin.buffer
while len(h := inp.read(5)) == 5:
    b = inp.read(struct.unpack('<I', h[1:])[0])
    if h[:1] == b'C': p.sendall(b[1:])
    elif h[:1] == b'S': open(o['--save'], 'w').close(); tell(b'R')
q.kill()
