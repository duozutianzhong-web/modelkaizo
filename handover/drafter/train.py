# train.py NAME START(published|scratch|NAME of an earlier run) PART(all|out) TOKENS LR SECONDS [EPOCHS]
from dr import *
name,start,part,tokens,lr,secs=sys.argv[1:7]; tokens,lr,secs=int(tokens),float(lr),float(secs); epochs=float(sys.argv[7]) if len(sys.argv)>7 else 1e9; T0=time.time(); torch.manual_seed(1); K=3
cs=data(['tr']); rng=np.random.default_rng(3); rng.shuffle(cs); use,n=[],0
for c in cs:
    if n<tokens: use.append(c); n+=len(c['tok'])
I=torch.load(R+'init.pt'); net=Net(I,start=='scratch')
if start not in('published','scratch'): net.load_state_dict({k:v.float() for k,v in torch.load(R+start+'.pt').items()})
tr=[v for k,v in net.p.items() if part=='all' or k in('M','b','norm_weight')]; [v.requires_grad_(False) for k,v in net.p.items() if not(part=='all' or k in('M','b','norm_weight'))]
opt=torch.optim.AdamW(tr,lr=lr,betas=(.9,.95),weight_decay=.01); B=4; per=(len(use)+B-1)//B; st=0; print(name,len(use),'conversations',n,'tokens,',sum(v.numel() for v in tr)//1000,'thousand numbers trained; %.0fs'%(time.time()-T0),flush=True); allv=len(net.hot); t1=time.time(); hist=[]
while True:
    if st%per==0: order=sorted(rng.permutation(len(use)),key=lambda i:len(use[i]['tok'])+rng.integers(60)); parts=[order[i:i+B] for i in range(0,len(order),B)]; rng.shuffle(parts)
    done=max((time.time()-t1)/secs,st/(per*epochs))
    if done>=1: break
    for g in opt.param_groups: g['lr']=lr*min(1,(st+1)/10)*(.5+.5*math.cos(math.pi*min(1,done)))
    aux,tok,ids,lp,ok=batch([use[i] for i in parts[st%per]],K); L=aux.shape[1]; sel=torch.unique(torch.cat([net.inv[ids[ok][:,:20]].ravel(),torch.randint(allv,(3000,))])); sel=sel[sel>=0]; back=torch.full((allv+1,),-1); back[sel]=torch.arange(len(sel)); loss=0
    with torch.autocast('cpu',dtype=torch.bfloat16): xs=net.steps(aux,tok,K)
    info=[]
    for j,x in enumerate(xs):
        m=ok[:,1+j:1+j+L]
        with torch.autocast('cpu',dtype=torch.bfloat16): q=net.logits(x[m],sel)
        q=q.log_softmax(-1); p=cut(lp[:,1+j:1+j+L][m]).exp(); i=back[net.inv[ids[:,1+j:1+j+L][m][:,:20]]]; qp=q.gather(1,i.clamp_min(0)); ce=-(p*qp).sum(1).mean(); al=torch.minimum(p,qp.exp()).sum(1).mean(); lam=torch.exp(-3*al.detach()); loss=loss+.7**j*(lam*ce+(1-lam)*(1-al)); info.append(al.item())
    opt.zero_grad(); loss.backward(); torch.nn.utils.clip_grad_norm_(tr,1.); opt.step(); st+=1; hist.append(info)
    if st%10==0: print('  step %d (epoch %.1f) overlap in training '%(st,st/per)+' '.join('%.3f'%x for x in np.mean(hist[-10:],0))+' %.0fs'%(time.time()-t1),flush=True)

if name.startswith(('all','scratch')): torch.save({k:v.bfloat16() for k,v in net.state_dict().items()},R+name+'.pt')
print('steps',st,'= epochs %.1f, %.0fs'%(st/per,time.time()-t1)); test(net,data(['test']),name=name)
import resource; print('  peak RAM %.2f GB'%(resource.getrusage(resource.RUSAGE_SELF).ru_maxrss/1e6))
