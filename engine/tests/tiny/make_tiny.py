# Random tiny models in the shape of real architectures: make_tiny.py ARCH OUT.gguf [FORMATS] [WIDTH] [guess]   (needs numpy and gguf)
# FORMATS: which the matrices get in turn, like Q4_K,IQ3_S; without them all are float32. They make the model four times as wide. WIDTH: of the layers without experts.
# guess: also the model that fills blocks of blanks for it, OUT.mkp.guess.
import sys, numpy as np
import gguf
from blocks import blocks, Formats
sys.argv=[open(x[1:],encoding='utf-8').read() if x[:1]=='@' else x for x in sys.argv]  # what is too long for a command lies in a file
arch,out=sys.argv[1],sys.argv[2]; rng=np.random.default_rng(7)
if arch in('glm5-next','qwen4exp'):
    import runpy,os; f='make_tiny_glm5.py' if arch=='glm5-next' else 'make_tiny_qwen4.py'; sys.argv=[f]+sys.argv[2:]; runpy.run_path(os.path.join(os.path.dirname(os.path.abspath(__file__)),f)); sys.exit()
ds=arch=='deepseek2'
if arch.startswith('gemma4'):  # gemma4: heads by layer, the last layers share the memory of earlier ones, embeddings by layer; gemma4-moe: experts beside a feed-forward part
    import runpy,os; sys.argv=['gemma4.py',*sys.argv[1:]]; runpy.run_path(os.path.join(os.path.dirname(os.path.abspath(__file__)),'make_tiny_gemma4.py')); sys.exit()
if arch in('nemotron_h','nemotron_h_moe','granitehybrid'):
    import runpy,os; sys.argv=['mamba.py',arch,out]; runpy.run_path(os.path.join(os.path.dirname(os.path.abspath(__file__)),'make_tiny_mamba.py')); sys.exit()
if arch.startswith('inkling2'):
    import runpy,os; sys.argv=['inkling.py',arch,out]; runpy.run_path(os.path.join(os.path.dirname(os.path.abspath(__file__)),'make_tiny_inkling.py')); sys.exit()
guesser='guess' in sys.argv and not arch.startswith('gemma4'); sys.argv=[x for x in sys.argv if x!='guess'] if guesser else sys.argv; formats=Formats(sys.argv[3] if len(sys.argv)>3 else '')
D,H,G,HD,FF,NL,V=64,4,2,16,128,5,320; wide=4 if formats.all and not ds else 1; D*=wide; HD*=wide; FF=int(sys.argv[4]) if len(sys.argv)>4 else FF*wide
w=gguf.GGUFWriter(out,arch); A=arch
def u(k,v): w.add_uint32(f'{A}.{k}',v)
def f(k,v): w.add_float32(f'{A}.{k}',v)
def T(n,*shape,scale=1.0):  # numpy order: (out, in)
    if t:=formats.next(shape): w.add_tensor(n,blocks(rng,t,shape,scale),raw_dtype=t)
    else: w.add_tensor(n,(rng.standard_normal(shape)*scale).astype(np.float32))
def norm(n,d): w.add_tensor(n,(1+0.3*rng.standard_normal(d)).astype(np.float32))
def bias(n,d): w.add_tensor(n,(0.2*rng.standard_normal(d)).astype(np.float32))
bs=list(range(33,127))+list(range(161,173))+list(range(174,256)); cs=bs[:]; k=0
for b in range(256):
    if b not in bs: bs.append(b); cs.append(256+k); k+=1
tok=[None]*256
for b,c in zip(bs,cs): tok[b]=chr(c)
tok+=['<|s%d|>'%i for i in range(V-256)]
u('context_length',4096); u('embedding_length',D); u('block_count',NL); G=1 if ds else H if arch=='olmoe' else G
spark=arch=='spark2_5'; HL=[H,2*H,H,2,H] if arch in('spark2_5','step35') else [H]*NL  # heads by layer
if HL!=[H]*NL: w.add_array(f'{A}.attention.head_count',HL)
else: u('attention.head_count',H)
lfm=arch.startswith('lfm'); conv=lambda l: lfm and l%3!=1  # short convolutions in place of attention
if lfm: w.add_array(f'{A}.attention.head_count_kv',[0 if conv(l) else G for l in range(NL)]); u('shortconv.l_cache',3)
else: u('attention.head_count_kv',G)
u('attention.key_length',32+16 if ds else HD); u('attention.value_length',32 if ds else HD); f('attention.layer_norm_rms_epsilon',1e-5)
net=arch in('qwen3next','qwen35','qwen35moe'); moe=arch in('qwen3vlmoe','qwen3next','qwen35moe','deepseek2','qwen2moe','qwen3moe','olmoe','granitemoe','glm4moe','mixtral','gpt-oss','flint','lfm2moe','step35'); ne,nu,fx=8,3,64*wide; SH=96 if arch in('step35','flint','qwen2moe','qwen3next','qwen35moe') else 64
u('feed_forward_length',FF if not moe or arch in('lfm2moe','flint','glm4moe','deepseek2','step35') else fx)
HD0=HD
if ds:
    HD=48; u('attention.key_length_mla',HD); u('attention.value_length_mla',32); u('attention.q_lora_rank',48); u('attention.kv_lora_rank',32)
if ds: u('rope.dimension_count',16)
elif arch!='glm4moe' and arch!='glm4': u('rope.dimension_count',HD)
else: u('rope.dimension_count',HD//2)
f('rope.freq_base',10000.0)
s=1/np.sqrt(D)
T('token_embd.weight',V,D,scale=1.0 if not arch.startswith('gemma') else s); norm('token_embd_norm.weight' if arch in('lfm2','lfm2moe') else 'output_norm.weight',D)
if arch not in('gemma','gemma2','gemma3'): T('output.weight',V,D,scale=3*s)
qb=arch in('gpt-oss','qwen2','qwen2vl','qwen2moe','glm4','glm4moe','seed_oss'); qkn=lfm or arch in('step35','flint','muse-glimmer','qwen3vl','qwen3vlmoe','qwen3next','qwen35','qwen35moe','qwen3','qwen3moe','gemma3','hunyuan-dense','glm4moe'); fulln=arch in('olmoe','olmo2')

post=arch in('lfm3','muse-glimmer','gemma2','gemma3','glm4','olmo2'); pre=arch!='olmo2'; fused=arch in('glm4','phi3'); lead=2 if arch in('lfm2moe','step35','flint','glm4moe','deepseek2') else 0
for l in range(NL):
    b=f'blk.{l}.'; H=HL[l]
    if pre: norm(b+'attn_norm.weight',D); norm(b+('post_attention_norm' if arch in('gpt-oss','glm4moe','seed_oss') or net else 'ffn_norm')+'.weight',D)
    if ds:
        T(b+'attn_q_a.weight',48,D,scale=s*2); norm(b+'attn_q_a_norm.weight',48); T(b+'attn_q_b.weight',H*HD,48,scale=s*2); T(b+'attn_kv_a_mqa.weight',32+16,D,scale=s*2); norm(b+'attn_kv_a_norm.weight',32)
        T(b+'attn_k_b.weight',H,32,HD-16,scale=s*2); T(b+'attn_v_b.weight',H,32,32,scale=s*2); T(b+'attn_output.weight',D,H*32,scale=s)
    elif net and l%4!=3:  # a gated delta net: two key heads, four value heads
        W=(2*2+4)*64
        if arch=='qwen35' and l==1: T(b+'attn_qkv_gate.weight',W+256,D,scale=s*2); T(b+'ssm_beta_alpha.weight',8,D,scale=s*2)
        else:
            if arch=='qwen3next' and l==1: T(b+'ssm_in.weight',W+256,D,scale=s*2)
            else: T(b+'attn_qkv.weight',W,D,scale=s*2); T(b+'attn_gate.weight',256,D,scale=s*2)
            if arch=='qwen3next': T(b+'ssm_ba.weight',8,D,scale=s*2)
            else: T(b+'ssm_beta.weight',4,D,scale=s*2); T(b+'ssm_alpha.weight',4,D,scale=s*2)
        T(b+'ssm_conv1d.weight',W,4,scale=0.5); w.add_tensor(b+'ssm_a',(-rng.uniform(0.02,1,4)).astype(np.float32)); bias(b+'ssm_dt.bias',4); norm(b+'ssm_norm.weight',64); T(b+'ssm_out.weight',D,256,scale=s*2)
    elif conv(l): T(b+'shortconv.in_proj.weight',3*D,D,scale=s*2); T(b+'shortconv.conv.weight',D,3,scale=0.6); T(b+'shortconv.out_proj.weight',D,D,scale=s*2)
    elif arch=='phi3': T(b+'attn_qkv.weight',(H+2*G)*HD,D,scale=s)
    else:
        for n,d in(('q',H*HD*(2 if net else 1)),('k',G*HD),('v',G*HD)):
            T(b+f'attn_{n}.weight',d,D,scale=s*(2 if n!='v' else 1))
            if qb: bias(b+f'attn_{n}.bias',d)
    linear=net and l%4!=3 or conv(l)
    if not ds and not linear: T(b+'attn_output.weight',D,H*HD,scale=s)
    if arch in('gpt-oss','flint'): w.add_tensor(b+'attn_sinks.weight',(3+rng.standard_normal(H)).astype(np.float32))
    if arch=='gpt-oss': bias(b+'attn_output.bias',D)
    if arch in('lfm3','spark2_5','step35') and not linear: T(b+'attn_gate.weight',H,D,scale=s*3)
    if arch=='muse-glimmer': T(b+'attn_gate.weight',H*HD,D,scale=s*2)
    if qkn and not linear: norm(b+'attn_q_norm.weight',HD); norm(b+'attn_k_norm.weight',HD)
    if fulln: norm(b+'attn_q_norm.weight',H*HD); norm(b+'attn_k_norm.weight',G*HD)
    if post: norm(b+'post_attention_norm.weight',D); norm(b+'post_ffw_norm.weight',D)
    if moe and l>=lead:
        T(b+'ffn_gate_inp.weight',ne,D,scale=s*2); T(b+'ffn_gate_exps.weight',ne,fx,D,scale=s*2); T(b+'ffn_up_exps.weight',ne,fx,D,scale=s*2); T(b+'ffn_down_exps.weight',ne,D,fx,scale=s*2)
        if arch=='gpt-oss':
            bias(b+'ffn_gate_inp.bias',ne)
            for n,d in(('gate',fx),('up',fx),('down',D)): w.add_tensor(b+f'ffn_{n}_exps.bias',(rng.standard_normal((ne,d))*0.3).astype(np.float32))
        if arch in('step35','flint','qwen2moe','glm4moe','deepseek2','qwen3next','qwen35moe'):
            for n,o,i in(('gate',SH,D),('up',SH,D),('down',D,SH)): T(b+f'ffn_{n}_shexp.weight',o if n!='down' else D,i if n!='down' else SH,scale=s*2)
            if arch in('qwen2moe','qwen3next','qwen35moe'): T(b+'ffn_gate_inp_shexp.weight',1,D,scale=s)
        if arch in('lfm2moe','step35','flint','glm4moe','deepseek2'): bias(b+'exp_probs_b.bias',ne)
    else:
        if not fused: T(b+'ffn_gate.weight',FF,D,scale=s*2)
        T(b+'ffn_up.weight',FF*(2 if fused else 1),D,scale=s*2); T(b+'ffn_down.weight',D,FF,scale=s*2)
if arch in('granite','granitemoe'): f('logit_scale',6.0); f('residual_scale',0.6); f('embedding_scale',3.0); f('attention.scale',0.1)
if moe: u('expert_count',ne); u('expert_used_count',nu); u('expert_feed_forward_length',fx)
if net: u('ssm.conv_kernel',4); u('ssm.inner_size',256); u('ssm.state_size',64); u('ssm.time_step_rank',4); u('ssm.group_count',2); u('full_attention_interval',4)
if arch.startswith('qwen35') or 'vl' in arch: w.add_array(f'{A}.rope.dimension_sections',[3,3,2,0])
if arch in('qwen2moe','qwen3next','qwen35moe'): u('expert_shared_feed_forward_length',96)
if arch in('step35','flint','glm4moe','deepseek2'): u('expert_shared_count',1); u('expert_shared_feed_forward_length',96); u('leading_dense_block_count',lead); f('expert_weights_scale',1.7); w.add_bool(f'{A}.expert_weights_norm',True); u('expert_gating_func',2)
if arch.startswith('gemma') and arch!='gemma': u('attention.sliding_window',32)
if arch=='gemma2': f('attn_logit_softcapping',50.0); f('final_logit_softcapping',30.0)
if arch=='phi3':
    u('rope.scaling.original_context_length',2048); f('rope.scaling.attn_factor',1.19); w.add_tensor('rope_factors_long.weight',np.linspace(1,9,HD//2).astype(np.float32)); w.add_tensor('rope_factors_short.weight',np.linspace(1,2,HD//2).astype(np.float32))
if arch=='mistral3':  # the attention gets sharper with every 32 tokens
    w.add_string(f'{A}.rope.scaling.type','yarn'); f('rope.scaling.factor',16.0); u('rope.scaling.original_context_length',32); f('rope.scaling.yarn_log_multiplier',1.0); f('attention.temperature_scale',0.1)
if arch=='muse-glimmer': u('attention.sliding_window',32); f('final_logit_softcapping',20.0); f('logit_scale',0.6)
if arch=='lfm2moe': u('leading_dense_block_count',lead); u('expert_gating_func',2)
if arch=='step35': w.add_array(f'{A}.swiglu_clamp_exp',[0.0,0.0,0.0,0.7,1.5]); w.add_array(f'{A}.swiglu_clamp_shexp',[0.0,0.0,0.5,0.0,0.9]); w.add_tensor('rope_freqs.weight',np.linspace(1,3,HD//2).astype(np.float32))
if spark or arch=='step35': u('attention.sliding_window',32); w.add_array(f'{A}.attention.sliding_window_pattern',[l!=2 for l in range(NL)]); f('rope.freq_base_swa',500.0)
if arch=='lfm3': u('attention.sliding_window',32); w.add_array(f'{A}.attention.sliding_window_pattern',[l!=4 for l in range(NL)]); f('rope.freq_base_swa',500.0); w.add_tensor('rope_freqs.weight',np.linspace(1,3,HD//2).astype(np.float32))
if arch in('gpt-oss','flint'): u('attention.sliding_window',32)
if arch=='gpt-oss': w.add_string(f'{A}.rope.scaling.type','yarn'); f('rope.scaling.factor',32.0); u('rope.scaling.original_context_length',64); u('expert_gating_func',3)
if arch=='flint': w.add_array(f'{A}.attention.sliding_window_pattern',[True,True,False,True,False]); w.add_array(f'{A}.attention.rope_pattern',[1,1,0,1,1])
import os
if os.environ.get('YARN'):
    w.add_string(f'{A}.rope.scaling.type','yarn'); f('rope.scaling.factor',8.0); u('rope.scaling.original_context_length',512)
    if ds: f('rope.scaling.yarn_log_multiplier',0.0707)
w.add_tokenizer_model('gpt2'); w.add_tokenizer_pre('gpt-2'); w.add_token_list(tok); w.add_token_types([1]*256+[3]*(V-256)); w.add_token_merges(['a b']); w.add_eos_token_id(V-1); w.add_bos_token_id(V-2)
w.write_header_to_file(); w.write_kv_data_to_file(); w.write_tensors_to_file(); w.close()
if guesser:
    A='dflash'; w=gguf.GGUFWriter(out[:-5]+'.mkp.guess',A); formats=Formats('Q4_K,Q8_0'); R,J=16,[1,2,4]; W,Q=G*HD,H*HD
    def h(n,*shape,scale=1.0): w.add_tensor(n,gguf.quants.quantize((rng.standard_normal(shape)*scale).astype(np.float32),gguf.GGMLQuantizationType.BF16),raw_dtype=gguf.GGMLQuantizationType.BF16)
    for k,v in {'block_count':2,'context_length':4096,'embedding_length':D,'feed_forward_length':FF,'attention.head_count':H,'attention.head_count_kv':G,'attention.key_length':HD,'attention.value_length':HD,'attention.sliding_window':32,'block_size':8,'conv_kernel_size':2,'conv_group_size':16,'selector_rank':R,'selector_top_k':16}.items(): u(k,v)
    f('attention.layer_norm_rms_epsilon',1e-5); f('rope.freq_base',10000.0); w.add_array('dflash.target_layers',J); w.add_uint32('tokenizer.ggml.mask_token_id',V-3)
    h('selector_hidden.weight',R,D,scale=s); h('selector_predecessor.weight',V,R,scale=0.3); h('selector_successor.weight',V,R,scale=0.3); T('fc.weight',D,len(J)*D,scale=s); norm('enc.output_norm.weight',D); norm('output_norm.weight',D)
    for l in range(2):
        b=f'blk.{l}.'; h(b+'attn_conv_proj.weight',D//4,D,scale=s/4); h(b+'ffn_conv_proj.weight',D//4,D,scale=s/4)
        for n in('attn','ffn'): w.add_tensor(b+n+'_conv_base',np.stack([np.ones((2,D)),np.zeros((2,D))],1).astype(np.float32)); norm(b+n+'_norm.weight',D)
        norm(b+'attn_q_norm.weight',HD); norm(b+'attn_k_norm.weight',HD); T(b+'attn_q.weight',Q,D,scale=s); T(b+'attn_k.weight',W,D,scale=s); T(b+'attn_v.weight',W,D,scale=s); T(b+'attn_output.weight',D,Q,scale=s)
        T(b+'ffn_gate.weight',FF,D,scale=s); T(b+'ffn_up.weight',FF,D,scale=s); T(b+'ffn_down.weight',D,FF,scale=s)
    w.write_header_to_file(); w.write_kv_data_to_file(); w.write_tensors_to_file(); w.close()
