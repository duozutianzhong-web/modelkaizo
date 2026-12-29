# Random tiny models in the shape of Gemma 4; called by make_tiny.py. After FORMATS, `many` makes 24 experts and takes 8 of them for a token.
import sys, numpy as np
import gguf
from blocks import blocks, Formats
kind,out=sys.argv[1],sys.argv[2]; rng=np.random.default_rng(7); moe=kind=='gemma4-moe'
D,H,FF,NL,V,P=64,4,128,6,320,16; local=[1,1,0,1,1,0]; kv=[2,2,1,2,2,1]; shared=0 if moe else 3; NE,NU,FX=(24,8,64) if 'many' in sys.argv else (8,3,64)
formats=Formats(sys.argv[3] if len(sys.argv)>3 and sys.argv[3] not in('guess','many') else '')
if formats.all: D*=4; FF*=4; FX*=4
w=gguf.GGUFWriter(out,'gemma4'); s=1/np.sqrt(D)
def u(k,v): w.add_uint32('gemma4.'+k,v)
def f(k,v): w.add_float32('gemma4.'+k,v)
def T(n,*shape,scale=1.0):  # numpy order: (out, in)
    if t:=formats.next(shape): w.add_tensor(n,blocks(rng,t,shape,scale),raw_dtype=t)
    else: w.add_tensor(n,(rng.standard_normal(shape)*scale).astype(np.float32))
def norm(n,d,scale=0.3): w.add_tensor(n,(1+scale*rng.standard_normal(d)).astype(np.float32))
bs=list(range(33,127))+list(range(161,173))+list(range(174,256)); cs=bs[:]; k=0
for b in range(256):
    if b not in bs: bs.append(b); cs.append(256+k); k+=1
tok=[None]*256
for b,c in zip(bs,cs): tok[b]=chr(c)
tok+=['<|s%d|>'%i for i in range(V-256)]
for k,v in (('context_length',4096),('embedding_length',D),('block_count',NL),('attention.head_count',H),('attention.key_length',32),('attention.value_length',32),('attention.key_length_swa',16),('attention.value_length_swa',16),
            ('rope.dimension_count',32),('rope.dimension_count_swa',16),('feed_forward_length',FF),('attention.sliding_window',32),('attention.shared_kv_layers',shared),('embedding_length_per_layer_input',0 if moe else P)): u(k,v)
w.add_array('gemma4.attention.head_count_kv',kv); w.add_array('gemma4.attention.sliding_window_pattern',[bool(x) for x in local])
f('attention.layer_norm_rms_epsilon',1e-6); f('rope.freq_base',1e6); f('rope.freq_base_swa',1e4); f('final_logit_softcapping',30.0)
if moe: u('expert_count',NE); u('expert_used_count',NU); u('expert_feed_forward_length',FX)
T('token_embd.weight',V,D,scale=s); norm('output_norm.weight',D); w.add_tensor('rope_freqs.weight',np.where(np.arange(16)<4,1,8).astype(np.float32))
if not moe: T('per_layer_token_embd.weight',V,P*NL,scale=0.3); T('per_layer_model_proj.weight',P*NL,D); norm('per_layer_proj_norm.weight',P)
for l in range(NL):
    b=f'blk.{l}.'; h=16 if local[l] else 32
    for n in ('attn_norm','post_attention_norm','ffn_norm','post_ffw_norm'): norm(b+n+'.weight',D)
    T(b+'attn_q.weight',H*h,D,scale=s*2); norm(b+'attn_q_norm.weight',h); T(b+'attn_output.weight',D,H*h,scale=s)
    if l<NL-shared:
        T(b+'attn_k.weight',kv[l]*h,D,scale=s*2); norm(b+'attn_k_norm.weight',h)
        if l: T(b+'attn_v.weight',kv[l]*h,D,scale=s)   # the first layer's values are its keys
    T(b+'ffn_gate.weight',FF,D,scale=s*2); T(b+'ffn_up.weight',FF,D,scale=s*2); T(b+'ffn_down.weight',D,FF,scale=s*2); norm(b+'layer_output_scale.weight',1,0.1)
    if moe:
        for n in ('pre_ffw_norm_2','post_ffw_norm_1','post_ffw_norm_2'): norm(b+n+'.weight',D)
        T(b+'ffn_gate_inp.weight',NE,D,scale=2); norm(b+'ffn_gate_inp.scale',D); norm(b+'ffn_down_exps.scale',NE); T(b+'ffn_down_exps.weight',NE,D,FX,scale=s*2)
        if l%2: T(b+'ffn_gate_up_exps.weight',NE,2*FX,D,scale=s*2)
        else: T(b+'ffn_gate_exps.weight',NE,FX,D,scale=s*2); T(b+'ffn_up_exps.weight',NE,FX,D,scale=s*2)
    else: T(b+'inp_gate.weight',P,D,scale=s*2); T(b+'proj.weight',D,P,scale=0.5); norm(b+'post_norm.weight',D)
w.add_tokenizer_model('gpt2'); w.add_tokenizer_pre('gpt-2'); w.add_token_list(tok); w.add_token_types([1]*256+[3]*(V-256)); w.add_token_merges(['a b']); w.add_eos_token_id(V-1); w.add_bos_token_id(V-2)
w.write_header_to_file(); w.write_kv_data_to_file(); w.write_tensors_to_file(); w.close()
if 'guess' in sys.argv:  # and the small model that guesses for it, as its makers publish it; with groups of words beside the dense one, without beside the other
    import json,struct
    E,parts,at=64,{},0; data=b''
    def put(n,a,t='BF16'):
        global at,data; b=(np.ascontiguousarray(a,np.float32).view(np.uint32)>>16).astype(np.uint16).tobytes() if t=='BF16' else a.astype(np.int64).tobytes()
        parts[n]={'dtype':t,'shape':list(a.shape),'data_offsets':[at,at+len(b)]}; at+=len(b); data+=b
    R=lambda *a:rng.standard_normal(a)*s; one=lambda n:1+0.3*rng.standard_normal(n)
    put('pre_projection.weight',R(E,2*D)); put('post_projection.weight',R(D,E)); put('model.norm.weight',one(E)); put('model.embed_tokens.weight',R(V,E)*4)
    if not moe: put('masked_embedding.token_ordering',rng.permutation(V),'I64'); put('masked_embedding.centroids.weight',R(V//16,E))
    for l in range(4):
        b,h=f'model.layers.{l}.',16 if l<3 else 32
        put(b+'self_attn.q_proj.weight',R(H*h,E)); put(b+'self_attn.q_norm.weight',one(h)); put(b+'self_attn.o_proj.weight',R(E,H*h)); put(b+'layer_scalar',one(1))
        for n,q in (('gate',(FF,E)),('up',(FF,E)),('down',(E,FF))): put(b+f'mlp.{n}_proj.weight',R(*q))
        for n in ('input','post_attention','pre_feedforward','post_feedforward'): put(b+n+'_layernorm.weight',one(E))
    j=json.dumps(parts).encode(); open(out[:-5]+'.mkp.guess','wb').write(struct.pack('<Q',len(j))+j+data)
