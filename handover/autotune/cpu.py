# cpu.py LABEL CMD...: speed and CPU seconds per token of prompt and generation
import os,subprocess,sys,re,time
label=sys.argv[1]; p=subprocess.Popen(['stdbuf','-oL',*sys.argv[2:]],stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
hz=os.sysconf('SC_CLK_TCK')
def cpu():
    f=open(f'/proc/{p.pid}/stat').read().rsplit(')',1)[1].split(); return (int(f[11])+int(f[12]))/hz
def stat(): return sum(int(x) for x in open('/proc/stat').readline().split()[1:4])/hz
loaded=prompt=0; b0=t0=0; out=[]; rep=0
for l in p.stdout:
    l=l.decode('utf-8','replace'); out.append(l)
    if l.startswith('loaded'): loaded=cpu()
    if l.startswith('prompt:'): prompt=cpu(); b0=stat(); t0=time.time()
_,st,ru=os.wait4(p.pid,0); end=ru.ru_utime+ru.ru_stime; others=(stat()-b0-(end-prompt))/max(.01,time.time()-t0)
t=''.join(out); a=re.search(r'prompt: (\d+) tokens, ([\d.]+)',t); g=re.search(r'generation: (\d+) tokens, ([\d.]+)',t); mb=re.findall(r'([\d.]+) MB read per token; peak RSS ([\d.]+)',t); io=re.findall(r'waiting for SSD ([\d.]+)',t); thr=re.search(r'(\d+) threads',t); ids=re.search(r'^gen:(.*)$',t,re.M)
if not a: print(label,'FAILED',t[-400:]); sys.exit(1)
import hashlib
print(f"{label:14} thr {thr[1] if thr else '?'} | load cpu {loaded:.1f} | prompt {a[1]} at {a[2]} tok/s, {(prompt-loaded)/int(a[1])*1000:.0f} ms cpu/tok"+(f" | gen {g[1]} at {g[2]} tok/s, {(end-prompt)/int(g[1])*1000:.0f} ms cpu/tok, {mb[-1][0]} MB/tok, ssd {io[-1] if io else '?'} ms, others {others:.1f} cpus, rss {mb[-1][1]} | {hashlib.md5(ids[1].encode()).hexdigest()[:6]}" if g else ''),flush=True)
