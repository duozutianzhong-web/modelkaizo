# min.py TARGET FILE : shortens an input as long as the program still ends the same way
import subprocess,sys,os
t,f=sys.argv[1:3]; env={**os.environ,'ASAN_OPTIONS':'verify_asan_link_order=0:detect_leaks=0','LD_PRELOAD':'/usr/libexec/coreutils/libstdbuf.so','_STDBUF_O':'0'}
def bad(d):
    open('min.in','wb').write(d); r=subprocess.run(['./fuzz',t,'run','min.in'],capture_output=True,env=env,timeout=60); return r.returncode, (r.stdout+r.stderr)[-300:]
d=open(f,'rb').read(); want=bad(d); print(want); n=len(d)//2
while n:
    i=0
    while i<len(d):
        c=d[:i]+d[i+n:]
        if bad(c)[0]==want[0]: d=c
        else: i+=n
    n//=2
print(d, bad(d)); open(f+'.min','wb').write(d)
