# Tokens that llama.cpp gives for tiny models, and whether the engine gives the same. expect.py ENGINE ARCH[:YARN][:QUANT]...
import json, os, socket, subprocess, sys, tempfile, time, urllib.request
S='/tmp/claude-0/s/353313142956/scratchpad'; T='/home/user/modelkaizo/.claude/worktrees/agent-a97179dc3d380407f/engine/tests/tiny'; L=S+'/lcpp/src/vendor/llama.cpp/build/bin'
known=json.load(open(T+'/expected.json')); prompt=known['prompt']; out={}
def theirs(gguf):
    p=subprocess.Popen([L+'/llama-server','-m',gguf,'--port','8275','--host','127.0.0.1','-c','1024','-t','2','-np','1','--no-warmup','-fa','off'],stdout=subprocess.DEVNULL,stderr=open(S+'/coverage/lserver.log','w'))
    try:
        for _ in range(300):
            if p.poll() is not None: return None
            try: urllib.request.urlopen('http://127.0.0.1:8275/health',timeout=2).read(); break
            except OSError: time.sleep(0.1)
        q=json.dumps({'prompt':prompt,'n_predict':20,'temperature':0,'return_tokens':True,'ignore_eos':False,'cache_prompt':False,'n_probs':2}).encode()
        r=json.loads(urllib.request.urlopen(urllib.request.Request('http://127.0.0.1:8275/completion',q,{'Content-Type':'application/json'}),timeout=60).read())
        gaps=[c['top_logprobs'][0]['logprob']-c['top_logprobs'][1]['logprob'] for c in r.get('completion_probabilities',[]) if len(c.get('top_logprobs',[]))>1]
        return r['tokens'],min(gaps) if gaps else -1
    finally: p.kill(); p.wait()
with tempfile.TemporaryDirectory(dir=S+'/coverage') as d:
    ids=d+'/ids.txt'; open(ids,'w').write(' '.join(map(str,prompt)))
    for a in sys.argv[2:]:
        arch,*more=a.split(':'); g,pack=d+'/m.gguf',d+'/m.mkp'; env={**os.environ,**({'YARN':'1'} if 'YARN' in more else {})}
        subprocess.run([S+'/ref/venv/bin/python',T+'/make_tiny.py',arch,g],check=True,env=env)
        for q in [m for m in more if m!='YARN']:
            r=subprocess.run([L+'/llama-quantize','--allow-requantize',g,d+'/q.gguf',q],capture_output=True,text=True)
            if r.returncode: print(a,'cannot be quantised',r.stderr[-300:]); continue
            os.replace(d+'/q.gguf',g)
        want=theirs(g)
        if want is None: print(a,'llama.cpp does not load it:',open(S+'/coverage/lserver.log').read()[-600:]); 
        r=subprocess.run([sys.argv[1],'pack',pack,g],capture_output=True,text=True)
        if r.returncode: print(a,'packing failed:',r.stdout[-300:],r.stderr[-300:]); continue
        for isa in ('avx512','avx2','scalar'):
            r=subprocess.run([sys.argv[1],'eval',pack,'--ids',ids,'--gen','21','--ram','1','--ctx','1024'],capture_output=True,text=True,env={**os.environ,'MK_ISA':isa})
            got=[l.split()[1:21] for l in r.stdout.splitlines() if l.startswith('gen:')]; got=list(map(int,got[0])) if got else None
            print(a,isa,'same' if want and got==want[0][:20] else 'DIFFERENT',f'smallest lead {want[1]:.3f}' if want else '','' if want and got==want[0][:20] else f'{got} {want} {r.stderr[-300:]}',flush=True)
        if want: out[a]=want[0][:20]
        os.remove(g); os.remove(pack)
json.dump(out,open(S+'/coverage/expected_new.json','w'))
