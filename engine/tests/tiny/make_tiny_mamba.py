# Random tiny models whose layers are mostly Mamba-2: nemotron_h (each layer is one of Mamba-2, attention, feed-forward), nemotron_h_moe (experts that
# work on shorter vectors), granitehybrid (every layer also has a feed-forward part); called by make_tiny.py
import sys, numpy as np
import gguf
arch,out=sys.argv[1],sys.argv[2]; rng=np.random.default_rng(7); granite=arch=='granitehybrid'; moe=arch=='nemotron_h_moe'
D,H,G,HD,V,FF=64,4,2,16,320,128; IN,HEADS,STATE,GROUPS=128,2,32,1 if granite else 2; NE,NU,FX,SHORT,SH=8,3,64,32,96
sorts='mmam' if granite else 'mfamfmf'; NL=len(sorts); w=gguf.GGUFWriter(out,arch); s=1/np.sqrt(D)
def u(k,v): w.add_uint32(f'{arch}.{k}',v)
def f(k,v): w.add_float32(f'{arch}.{k}',v)
def T(n,*shape,scale=1.0): w.add_tensor(n,(rng.standard_normal(shape)*scale).astype(np.float32))   # numpy order: (out, in)
def norm(n,*d): w.add_tensor(n+'.weight',(1+0.3*rng.standard_normal(d)).astype(np.float32))
bs=list(range(33,127))+list(range(161,173))+list(range(174,256)); cs=bs[:]; k=0
for b in range(256):
    if b not in bs: bs.append(b); cs.append(256+k); k+=1
tok=[None]*256
for b,c in zip(bs,cs): tok[b]=chr(c)
tok+=['<|s%d|>'%i for i in range(V-256)]
u('context_length',4096); u('embedding_length',D); u('block_count',NL); u('attention.head_count',H); w.add_array(f'{arch}.attention.head_count_kv',[G if x=='a' else 0 for x in sorts]); u('attention.key_length',HD); u('attention.value_length',HD)
f('attention.layer_norm_rms_epsilon',1e-5); f('attention.layer_norm_epsilon',1e-5); u('ssm.conv_kernel',4); u('ssm.inner_size',IN); u('ssm.state_size',STATE); u('ssm.time_step_rank',HEADS); u('ssm.group_count',GROUPS); u('rope.dimension_count',HD); f('rope.freq_base',10000.0)
if granite: u('feed_forward_length',FF); f('logit_scale',6.0); f('residual_scale',0.6); f('embedding_scale',3.0); f('attention.scale',0.1); w.add_bool(f'{arch}.rope.scaling.finetuned',False)
else: w.add_array(f'{arch}.feed_forward_length',[(FX if moe else FF) if x=='f' else 0 for x in sorts])
if moe: u('expert_count',NE); u('expert_used_count',NU); u('expert_feed_forward_length',FX); u('expert_shared_feed_forward_length',SH); u('expert_shared_count',1); w.add_bool(f'{arch}.expert_weights_norm',True); f('expert_weights_scale',2.5); u('moe_latent_size',SHORT)
T('token_embd.weight',V,D); norm('output_norm',D); T('output.weight',V,D,scale=3*s)
for l,x in enumerate(sorts):
    b=f'blk.{l}.'; norm(b+'attn_norm',D)
    if x=='m':
        W=IN+2*GROUPS*STATE; T(b+'ssm_in.weight',IN+W+HEADS,D,scale=s*2); T(b+'ssm_conv1d.weight',W,4,scale=0.5); T(b+'ssm_conv1d.bias',W,scale=0.2); T(b+'ssm_dt.bias',HEADS,scale=0.5); w.add_tensor(b+'ssm_a',(-rng.uniform(0.02,1,(HEADS,1))).astype(np.float32)); T(b+'ssm_d',HEADS,1)
        norm(b+'ssm_norm',GROUPS,IN//GROUPS); T(b+'ssm_out.weight',D,IN,scale=s*2)
    if x=='a':
        for n,d in(('q',H*HD),('k',G*HD),('v',G*HD)): T(b+f'attn_{n}.weight',d,D,scale=s*2)
        T(b+'attn_output.weight',D,H*HD,scale=s)
    if granite: norm(b+'ffn_norm',D); T(b+'ffn_gate.weight',FF,D,scale=s*2)
    if x!='f' and not granite: continue
    if not moe:
        T(b+'ffn_up.weight',FF,D,scale=s*2); T(b+'ffn_down.weight',D,FF,scale=s)
        if not granite: T(b+'ffn_up.bias',FF,scale=0.2); T(b+'ffn_down.bias',D,scale=0.2)
        continue
    T(b+'ffn_gate_inp.weight',NE,D,scale=s*2); T(b+'exp_probs_b.bias',NE,scale=0.2); T(b+'ffn_latent_down.weight',SHORT,D,scale=s*2); T(b+'ffn_latent_up.weight',D,SHORT,scale=s*2)
    T(b+'ffn_up_exps.weight',NE,FX,SHORT,scale=s*2); T(b+'ffn_down_exps.weight',NE,SHORT,FX,scale=s*2); T(b+'ffn_up_shexp.weight',SH,D,scale=s*2); T(b+'ffn_down_shexp.weight',D,SH,scale=s)
w.add_tokenizer_model('gpt2'); w.add_tokenizer_pre('gpt-2'); w.add_token_list(tok); w.add_token_types([1]*256+[3]*(V-256)); w.add_token_merges(['a b']); w.add_eos_token_id(V-1); w.add_bos_token_id(V-2)
w.write_header_to_file(); w.write_kv_data_to_file(); w.write_tensors_to_file(); w.close()
