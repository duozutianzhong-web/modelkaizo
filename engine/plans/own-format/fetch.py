# Piecewise reading of the public originals: a few experts and small slices of fixed matrices in bf16, and the same experts from the public 2-bit file. A few MB.
import subprocess,struct,json,sys,time,numpy as np
sys.path.insert(0,'.'); import ggufhead as G
O='../6-data/'; B='https://huggingface.co/Qwen/Qwen4-35B-A3B/resolve/main/'; U='https://huggingface.co/unsloth/Qwen4-35B-A3B-GGUF/resolve/main/UD-Q2_K_XL/Qwen4-35B-A3B-UD-Q2_K_XL-00001-of-00002.gguf'
def rng(u,a,n):
    for t in range(4):
        b=subprocess.run(['curl','-sSL','-m','90','-r',f'{a}-{a+n-1}',u],capture_output=True).stdout
        if len(b)==n: return b
        print('retry',len(b),b[:80]); time.sleep(20)
    raise SystemExit('no data')
idx=json.load(open('../6-web/qwen-index.json'))['weight_map']; HD={}
def hdr(f):
    if f not in HD: n=struct.unpack('<Q',rng(B+f,0,8))[0]; HD[f]=(n,json.loads(rng(B+f,8,n)))
    return HD[f]
def bf(name,first,rows,out):   # rows of the flattened tensor
    f=idx[name]; n,h=hdr(f); t=h[name]; c=t['shape'][-1]; print(name,f,t['dtype'],t['shape']); b=rng(B+f,8+n+t['data_offsets'][0]+first*c*2,rows*c*2)
    np.save(O+out,(np.frombuffer(b,'<u2').astype('u4')<<16).view('f4').reshape(rows,c)); 
kv,T,e=G.head(U,11300000); al=kv.get('general.alignment') or 32; base=(e+al-1)//al*al; W={n:(ne,t,o) for n,ne,t,o in T}
L='model.language_model.layers.%d.'
for l in (5,37):
    for x in (17,200):
        bf(L%l+'mlp.experts.gate_up_proj',x*1024,1024,f'gu_{l}_{x}.npy'); bf(L%l+'mlp.experts.down_proj',x*2048,2048,f'dn_{l}_{x}.npy')
        for p in ('gate','up','down'):
            ne,t,o=W[f'blk.{l}.ffn_{p}_exps.weight']; ty=G.TY[t]; rb=ne[0]//ty[1]*ty[2]; b=rng(U,base+o+x*ne[1]*rb,ne[1]*rb); open(O+f'ud_{p}_{l}_{x}.{ty[0]}','wb').write(b); print(p,ne,ty[0],len(b))
bf(L%5+'linear_attn.in_proj_qkv.weight',0,512,'qkv_5.npy'); bf(L%5+'linear_attn.out_proj.weight',0,512,'out_5.npy'); bf('lm_head.weight',5000,512,'head.npy'); bf(L%5+'attn_hyper_connection.input_mix_weight_up.weight',0,2048,'hcup_5.npy'); bf(L%5+'mlp.gate.weight',0,256,'router_5.npy')
