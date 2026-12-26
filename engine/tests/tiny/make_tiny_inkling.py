# Random tiny models in the shape of Inkling 2, plain (inkling2) and with middle layers that run three times (inkling2_loop); called by make_tiny.py
import sys, numpy as np
import gguf
arch,out=sys.argv[1],sys.argv[2]; rng=np.random.default_rng(7); loop=arch=='inkling2_loop'
D,H,G,HD,NL,V,NE,NU,FX=64,4,2,16,6,320,8,3,64; REL,FAR,NEAR,CONV,PAD,RANK=8,48,32,4,336,16; local=[l%3!=2 for l in range(NL)]
w=gguf.GGUFWriter(out,arch); s=1/np.sqrt(D)
def u(k,v): w.add_uint32(f'{arch}.{k}',v)
def f(k,v): w.add_float32(f'{arch}.{k}',v)
def T(n,*shape,scale=1.0): w.add_tensor(n+'.weight',(rng.standard_normal(shape)*scale).astype(np.float32))   # numpy order: (out, in)
def norm(n,*d): w.add_tensor(n+'.weight',(1+0.3*rng.standard_normal(d)).astype(np.float32))
bs=list(range(33,127))+list(range(161,173))+list(range(174,256)); cs=bs[:]; k=0
for b in range(256):
    if b not in bs: bs.append(b); cs.append(256+k); k+=1
tok=[None]*256
for b,c in zip(bs,cs): tok[b]=chr(c)
tok+=['<|s%d|>'%i for i in range(V-256)]
u('context_length',4096); u('embedding_length',D); u('block_count',NL); u('attention.head_count',H); u('attention.head_count_kv',G); u('attention.key_length',HD); u('attention.value_length',HD); f('attention.layer_norm_rms_epsilon',1e-5)
f('attention.qk_clip',3.0); u('attn_res.block_size',2); u('shortconv.l_cache',CONV); u('attention.relative_length',REL); u('attention.relative_extent',FAR); f('attention.relative_clip',2.0); u('attention.log_scale_floor',20); f('attention.log_scale_alpha',0.2)
u('vocab_size',PAD); u('vocab_size_unpadded',V); u('feed_forward_length',FX); u('expert_feed_forward_length',FX); u('expert_count',NE); u('expert_used_count',NU); f('expert_weights_scale',1.5); f('activation.situ_beta',4.0); f('activation.situ_linear_beta',3.0); f('final_logit_softcapping',30.0)
u('attention.sliding_window',NEAR); w.add_array(f'{arch}.attention.sliding_window_pattern',local)
if loop: u('loop.start',2); u('loop.end',6); u('loop.count',3); u('loop.gate_rank',RANK)
T('token_embd',PAD,D); norm('token_embd_norm',D); norm('output_norm',D); T('output',PAD,D,scale=3*s); T('output_res_query',D,scale=0.7)
for l in range(NL):
    b=f'blk.{l}.'; near=local[l]
    T(b+'attn_q',H*HD,D,scale=s*2); T(b+'attn_k',G*HD,D,scale=s*2); T(b+'attn_v',G*HD,D,scale=s); T(b+'attn_output',D,H*HD,scale=s*2); T(b+'attn_gate',H*HD,D,scale=s*2)
    norm(b+'attn_q_clip',H,HD); T(b+'attn_sink_proj',H,D,scale=s*2); T(b+'attn_rel',H*REL,D,scale=s); T(b+'attn_rel_bias',NEAR if near else FAR,REL); norm(b+'attn_rel_clip',H,REL)
    T(b+'attn_k_conv',G*HD,CONV,scale=0.4); T(b+'attn_v_conv',G*HD,CONV,scale=0.4); T(b+'attn_post_conv',D,CONV,scale=0.4); T(b+'ffn_post_conv',D,CONV,scale=0.4)
    if near: norm(b+'attn_norm',D)
    else:
        for n in 'qkv': norm(b+f'attn_{n}_inp_norm',D)
        for n in 'kv': T(b+f'attn_{n}_conv_proj',CONV*G,D,scale=s/2)
    if l and near: T(b+'attn_res_query',D,scale=0.7)
    elif l: T(b+'attn_res_query',3,D,scale=0.7)
    T(b+'ffn_res_query',D,scale=0.7); norm(b+'ffn_norm',D); T(b+'ffn_gate_inp',NE,D,scale=s*2); w.add_tensor(b+'exp_probs_b.bias',(0.2*rng.standard_normal(NE)).astype(np.float32)); T(b+'ffn_gate_up_exps',NE,2*FX,D,scale=s*2); T(b+'ffn_down_exps',NE,D,FX,scale=s*2)
    if loop and 2<=l<6:
        T(b+'loop_msg_query',4,D,scale=0.7)
        for n in('q','k','v','ffn'): T(b+f'loop_{n}_ctrl_down',RANK,2*D,scale=s); T(b+f'loop_{n}_ctrl_gain',D,RANK,scale=0.25); T(b+f'loop_{n}_ctrl_forget',D,RANK,scale=0.25)
w.add_tokenizer_model('gpt2'); w.add_tokenizer_pre('gpt-2'); w.add_token_list(tok); w.add_token_types([1]*256+[3]*(V-256)); w.add_token_merges(['a b']); w.add_eos_token_id(V-1); w.add_bos_token_id(V-2)
w.write_header_to_file(); w.write_kv_data_to_file(); w.write_tensors_to_file(); w.close()
