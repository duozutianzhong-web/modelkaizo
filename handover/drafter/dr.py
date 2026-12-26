# An EAGLE-3 drafter for Qwen3-0.6B: loading, forward pass over chains of guesses, scoring as the engine would use it
import numpy as np,torch,json,struct,math,time,os,sys
import torch.nn.functional as F
torch.set_num_threads(2); D=1024; R='@S@/drafter/rec/'
def data(names):
    out=[]; names=[f[:-4] for f in sorted(os.listdir(R)) if f.endswith('.npz') and f.startswith(tuple(names))]
    for n in names:
        z=np.load(R+n+'.npz'); a={k:z[k] for k in z.files}; o=0
        for p,kind,m in a['conv']:
            s=slice(o,o+m); o+=m
            if m>24: out.append(dict(prompt=int(p),kind=int(kind),**{k:a[k][s] for k in('aux','tok','given','ids','lp')}))
    return out
def prep(names):  # what all runs share: the published drafter, its output rows and the model's own rows for the tokens that occur
    hot=np.unique(np.concatenate([np.concatenate([c['ids'][:,:20].ravel(),c['tok']]) for c in data(names)])); f=open(R+'head.safetensors','rb'); n=struct.unpack('<Q',f.read(8))[0]; h=json.loads(f.read(n)); base=8+n; T={}
    def get(k):
        a,b=h[k]['data_offsets']; f.seek(base+a); b=f.read(b-a); return torch.frombuffer(bytearray(b),dtype={'BF16':torch.bfloat16,'I64':torch.int64,'BOOL':torch.uint8}[h[k]['dtype']]).reshape(h[k]['shape'])
    d2t=get('d2t'); t=torch.arange(32000)+d2t; mask=get('t2d').bool(); assert (mask.nonzero().ravel()==t).all()
    W=get('lm_head.weight').float()
    g=open('/home/user/models/small/Qwen3-0.6B-Q8_0.gguf','rb'); sys.path.insert(0,'@S@/drafter/src'); from ggufhead import parse
    M,mb,_=parse(g); sh,ty,o=M['token_embd.weight']; assert ty==8 and sh==(1024,151936),(sh,ty); mm=np.memmap('/home/user/models/small/Qwen3-0.6B-Q8_0.gguf',np.uint8,'r',mb+o,(151936,32,34))
    def rows(i): b=np.array(mm[i]); return torch.from_numpy((b[:,:,2:].view(np.int8).astype(np.float32)*b[:,:,:2].copy().view(np.float16).astype(np.float32)).reshape(len(i),1024))
    E=rows(t.numpy()); M0=torch.linalg.solve(E.T@E+1e-2*(E*E).sum()/1024*torch.eye(1024),E.T@W); print('output rows explained by the model\'s own: %.3f'%(1-((W-E@M0)**2).sum()/(W**2).sum()))
    Eh=rows(hot); inv=torch.full((151936,),-1); inv[t]=torch.arange(32000); at=inv[torch.from_numpy(hot)]; Wfix=torch.zeros(len(hot),1024); k=at>=0; Wfix[k]=W[at[k]]-(Eh@M0)[k]
    for k_ in h:
        if k_.startswith(('fc','mid','norm')): T[k_]=get(k_).clone()
    f.close(); os.remove(R+'head.safetensors')
    torch.save(dict(net=T,M=M0,E=Eh.half(),Wfix=Wfix.half(),covered=k,hot=torch.from_numpy(hot)),R+'init.pt'); print(len(hot),'words,',int(k.sum()),'known to the published drafter')
class Net(torch.nn.Module):
    def __init__(s,I,scratch=False):
        super().__init__(); s.E=I['E'].float(); s.Wfix=I['Wfix'].float(); s.covered=I['covered']; s.hot=I['hot']; s.inv=torch.full((151936,),-1); s.inv[s.hot]=torch.arange(len(s.hot)); s.scale=torch.from_numpy(np.load(R+'scale.npy')); s.order=0; s.p=torch.nn.ParameterDict()
        for k,v in I['net'].items(): v=v.float(); s.p[k.replace('.','_')]=torch.nn.Parameter((torch.ones_like(v) if v.dim()==1 else torch.randn_like(v)/v.shape[1]**.5*(.3 if 'o_proj' in k or 'down' in k else 1)) if scratch else v)
        s.p['M']=torch.nn.Parameter(torch.eye(D)*.1 if scratch else I['M'].float()); s.p['b']=torch.nn.Parameter(torch.zeros(D))
        if scratch: s.Wfix=torch.zeros_like(s.Wfix)
        f=1e6**(-torch.arange(0,128,2)/128); a=torch.arange(1024)[:,None]*f; s.cos,s.sin=a.cos(),a.sin()
    def rms(s,x,w): x=x.float(); return x*torch.rsqrt(x.pow(2).mean(-1,keepdim=True)+1e-6)*w
    def rot(s,x,pos): c,n=s.cos[pos],s.sin[pos]; a,b=x[...,:64],x[...,64:]; return torch.cat([a*c-b*n,a*n+b*c],-1)
    def steps(s,aux,tok,K):  # aux [B,L,3072], tok [B,L+K]: at place i the states of token i and the tokens i+1.. ; returns the K outputs before the last norm
        p=s.p; B,L=aux.shape[:2]; x=F.linear(aux.float()*s.scale,p['fc_weight']); mask=torch.full((L,L),float('-inf')).triu(1); Ks,Vs,out=[],[],[]
        for j in range(K):
            e=s.E[s.inv[tok[:,1+j:1+j+L]].clamp_min(0)]; h=s.rms(x,p['midlayer_hidden_norm_weight']); e=s.rms(e,p['midlayer_input_layernorm_weight']); z=torch.cat([e,h],-1)
            q,k,v=(F.linear(z,p[f'midlayer_self_attn_{n}_proj_weight']).view(B,L,-1,128).transpose(1,2).float() for n in 'qkv'); pos=torch.arange(L)+j; q=s.rot(q,pos); k=s.rot(k,pos); k=k.repeat_interleave(2,1); v=v.repeat_interleave(2,1)
            if j==0: K0,V0=k,v; a=F.scaled_dot_product_attention(q,k,v,attn_mask=mask)
            else:
                Ks.append(k); Vs.append(v); sc=torch.cat([q@K0.transpose(2,3)/128**.5+mask]+[(q*y).sum(-1,keepdim=True)/128**.5 for y in Ks],-1).softmax(-1); a=sc[...,:L]@V0
                for i,y in enumerate(Vs): a=a+sc[...,L+i:L+i+1]*y
            x=x+F.linear(a.transpose(1,2).reshape(B,L,2048),p['midlayer_self_attn_o_proj_weight']); y=s.rms(x,p['midlayer_post_attention_layernorm_weight'])
            x=x+F.linear(F.silu(F.linear(y,p['midlayer_mlp_gate_proj_weight']))*F.linear(y,p['midlayer_mlp_up_proj_weight']),p['midlayer_mlp_down_proj_weight']); out.append(x)
        return out
    def logits(s,x,sel=None): z=s.rms(x,s.p['norm_weight'])+s.p['b']; E,W=(s.E,s.Wfix) if sel is None else (s.E[sel],s.Wfix[sel]); return (F.linear(F.linear(z,s.p['M']),E)+F.linear(z,W)).float()
def cut(l):  # log probabilities, best first -> those left by top_k 20, top_p 0.95, normalised
    l=l[...,:20]; p=l.exp(); return torch.log(torch.where(p.cumsum(-1)-p<.95*p.sum(-1,keepdim=True),p,0*p).clamp_min(1e-30)).log_softmax(-1)
def batch(cs,K):
    L=max(len(c['tok']) for c in cs)-1; B=len(cs); aux=torch.zeros(B,L,3072,dtype=torch.int8); tok=torch.zeros(B,L+K+1,dtype=torch.long); ids=torch.zeros(B,L+K+1,32,dtype=torch.long); lp=torch.full((B,L+K+1,32),-60.); ok=torch.zeros(B,L+K+1,dtype=torch.bool)
    for b,c in enumerate(cs): n=len(c['tok']); aux[b,:n-1]=torch.from_numpy(c['aux'][:n-1]); tok[b,:n]=torch.from_numpy(c['tok']).long(); ids[b,:n]=torch.from_numpy(c['ids']).long(); lp[b,:n]=torch.from_numpy(c['lp'].astype(np.float32)); ok[b,:n-1]=torch.from_numpy(c["given"][:n-1]==0)
    return aux,tok,ids,lp,ok  # ok: a distribution was drawn from here
gum=lambda s:-torch.log(-torch.log(torch.rand(s).clamp(1e-12,1-1e-7)))
@torch.no_grad()
def test(net,cs,K=5,draws=4,out=R[:-4]+'out/',name=None,covered_only=False):
    torch.manual_seed(7); res={k:[] for k in(0,1,2)}; t0=time.time()
    for a in range(0,len(cs),4):
        aux,tok,ids,lp,ok=batch(cs[a:a+4],K); B,L=aux.shape[:2]; xs=net.steps(aux,tok,K); M=torch.zeros(B,L,K,draws,dtype=torch.bool); C=torch.zeros(B,L,K,draws); top=torch.zeros(B,L,K,dtype=torch.bool); ov=torch.zeros(B,L,K); V=torch.zeros(B,L,K,dtype=torch.bool)
        for j,x in enumerate(xs):
            s=slice(1+j,1+j+L); q=net.logits(x)
            if covered_only: q[...,~net.covered]=-1e9
            q=q.log_softmax(-1); qt=q.topk(20,-1); ql=cut(qt.values); qi=net.hot[qt.indices]; pi=ids[:,s,:20]; pl=cut(lp[:,s]); y=torch.zeros(B,L,dtype=torch.long); m=tok[:,2+j:2+j+L]; y[:,:m.shape[1]]=m; V[:,:,j]=ok[:,s]
            same=qi[...,:,None]==pi[...,None,:]; pq=(same*pl[...,None,:].exp()).sum(-1); ov[:,:,j]=torch.minimum(pq,ql.exp()).sum(-1); top[:,:,j]=qi[...,0]==pi[...,0]
            for d in range(draws):  # noise given that the model drew y, shared with the drafter
                G=gum(pl.shape[:2]+(1,)); isy=pi==y[...,None]; v=pl+gum(pl.shape); v=-torch.log(torch.exp(-G)+torch.exp(-v)); v=torch.where(isy,G,v); nz=v-pl; nz=torch.where(pl<-60,gum(pl.shape),nz)
                nq=torch.where(same.any(-1),(same*nz[...,None,:]).sum(-1),gum(ql.shape)); w=(ql+nq).argmax(-1,keepdim=True); M[:,:,j,d]=qi.gather(-1,w)[...,0]==y; C[:,:,j,d]=ql.gather(-1,w)[...,0].exp()
        for b,c in enumerate(cs[a:a+4]): v=V[b]; res[c['kind']].append((M[b].numpy(),C[b].numpy(),top[b].numpy(),ov[b].numpy(),v.numpy()))
    lines=[]
    for k,nm in enumerate(('Japanese','English','code')):
        if not res[k]: continue
        M,C,T,O,V=(np.concatenate([r[i] for r in res[k]]) for i in range(5)); run=np.cumprod(M,1); one=V.all(1); before=np.concatenate([np.ones_like(run[:,:1]),run[:,:-1]],1)
        lines.append(f'  {nm:8} {int(V[:,0].sum()):5} places | greedy '+' '.join('%.3f'%T[V[:,j],j].mean() for j in range(K))+' | overlap '+' '.join('%.3f'%O[V[:,j],j].mean() for j in range(K))+' | T=1 right if reached '+' '.join('%.3f'%(run[one,j].sum()/before[one,j].sum()) for j in range(K))+' | tokens per pass of %d guesses %.2f'%(K,1+run[one].sum((1)).mean()))
    print('\n'.join(lines),'\n  scored in %.0fs'%(time.time()-t0),flush=True)
    if name: os.makedirs(out,exist_ok=True); np.savez_compressed(out+name+'.npz',**{f'{k}_{i}_{n}':r[j] for k in res for i,r in enumerate(res[k]) for j,n in((0,'M'),(1,'C'),(4,'V'))})
