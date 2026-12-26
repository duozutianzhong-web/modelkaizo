# which tensors of the published tuned look-ahead block differ from Qwen's own (range requests only)
import json,struct,subprocess,sys,time
import numpy as np
def rng(u,a,n):
    for k in range(4):
        r=subprocess.run(['curl','-sL','-m','90','-r',f'{a}-{a+n-1}',u],capture_output=True); 
        if len(r.stdout)==n: return r.stdout
        time.sleep(3)
    raise SystemExit('range failed: '+u+' '+str(r.stdout[:200]))
def head(u): n=struct.unpack('<Q',rng(u,0,8))[0]; return json.loads(rng(u,8,n)),8+n
base='https://huggingface.co/%s/resolve/main/'
def index(repo): return json.loads(subprocess.run(['curl','-sL','-m','60',base%repo+'model.safetensors.index.json'],capture_output=True).stdout)['weight_map']
A,B='Qwen/Qwen4-35B-A3B','Gerombo/Qwen4-35B-A3B-Unbound-MTPv6-BF16'
ia,ib=index(A),index(B); ka=[k for k in ia if 'mtp' in k]; kb=[k for k in ib if 'mtp' in k]; print(len(ka),len(kb),set(ia[k] for k in ka),set(ib[k] for k in kb)); ha={f:head(base%A+f) for f in set(ia[k] for k in ka)}; hb={f:head(base%B+f) for f in set(ib[k] for k in kb)}
print('only in one:',sorted(set(ka)^set(kb))[:10])
f16=lambda b:(np.frombuffer(b,'<u2').astype('<u4')<<16).view('<f4')
rows=[]; ex=0
for k in sorted(set(ka)&set(kb)):
    if '.experts.' in k:
        ex+=1
        if ex%97: continue
    (h,o),(g,p)=ha[ia[k]],hb[ib[k]]; a,b=h[k],g[k]; n=min(a['data_offsets'][1]-a['data_offsets'][0],400000)
    if a['dtype']!=b['dtype'] or a['shape']!=b['shape']: print(k,a['dtype'],a['shape'],b['dtype'],b['shape']); continue
    x,y=rng(base%A+ia[k],o+a['data_offsets'][0],n),rng(base%B+ib[k],p+b['data_offsets'][0],n); time.sleep(.3)
    if a['dtype']=='BF16': X,Y=f16(x),f16(y); print('%-60s %-14s %s'%(k,a['shape'],'same' if x==y else 'changed by %.2f%%'%(100*np.linalg.norm(X-Y)/np.linalg.norm(X))),flush=True)
    else: print(k,a['dtype'],a['shape'],x==y)
