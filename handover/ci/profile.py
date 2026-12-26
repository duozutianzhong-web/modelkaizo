import json, os, subprocess, sys, time, resource, tempfile
prog=sys.argv[1]; T='/home/user/modelkaizo/.claude/worktrees/agent-a94aa2b421f16b15f/engine/tests/tiny'; known=json.load(open(T+'/expected.json')); S='/tmp/claude-0/s/353313142956/scratchpad/ci'
os.makedirs(S+'/m',exist_ok=True); d=S+'/m'; ids=d+'/ids.txt'; open(ids,'w').write(' '.join(map(str,known['prompt'])))
def run(name,a,**env):
    r0=resource.getrusage(resource.RUSAGE_CHILDREN); t=time.time(); r=subprocess.run(a,capture_output=True,text=True,errors='replace',env={**os.environ,**env}); dt=time.time()-t; r1=resource.getrusage(resource.RUSAGE_CHILDREN)
    print(f'{name:28} {dt:6.2f}s cpu {r1.ru_utime-r0.ru_utime:6.2f}+{r1.ru_stime-r0.ru_stime:5.2f} exit {r.returncode}',flush=True); return r
for arch in sys.argv[2].split(','):
    g,p=f'{d}/{arch}.gguf',f'{d}/{arch}.mkp'
    run(arch+' make',[sys.executable,T+'/make_tiny.py',arch,g]); run(arch+' pack',[prog,'pack',p,g])
    for th in ([],['--threads','2'],['--threads','1']):
        for isa in ('avx512','scalar'):
            run(f'{arch} eval {isa} {th}',[prog,'eval',p,'--ids',ids,'--gen','21','--ram','1','--ctx','1024',*th],MK_ISA=isa)
        r=run(f'{arch} selftest {th}',[prog,'selftest',p,'--ids',ids,'--dir',d,'--ram','1',*th])
    print(r.stdout)
