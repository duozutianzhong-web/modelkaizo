"""Stands for `modelkaizo machine` where that is to be compared: the same command line and the same port on its input and output, but QEMU. First argument: the kernel."""
import os, sys

a = sys.argv[2:]; kernel = sys.argv[1]; memory = '256'; disks = []
for k, v in zip(a[::2], a[1::2]):
    if k == '--memory': memory = v
    elif k in ('--disk', '--out'): disks.append((v, k == '--disk'))
    else: sys.exit('qemu.py does not know ' + k)
line = ['qemu-system-riscv64', '-M', 'virt', '-m', memory, '-display', 'none', '-no-reboot', '-serial', 'none', '-monitor', 'none', '-kernel', kernel, '-append', 'console=hvc0 quiet panic=-1', '-global', 'virtio-mmio.force-legacy=false',
        '-device', 'virtio-serial-device', '-chardev', 'file,id=c,path=/dev/stderr', '-device', 'virtconsole,chardev=c', '-chardev', 'stdio,id=p,signal=off', '-device', 'virtserialport,chardev=p,name=modelkaizo', '-device', 'virtio-rng-device']
for i, (d, kept) in enumerate(disks): line += ['-drive', f'file={d},format=raw,if=none,id=d{i},readonly={"on" if kept else "off"}', '-device', f'virtio-blk-device,drive=d{i}']
os.execvp(line[0], line)
