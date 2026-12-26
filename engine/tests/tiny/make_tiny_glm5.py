# Random tiny GLM-5.3; called by make_tiny.py: make_tiny.py glm5-next OUT.gguf [PART] [FORMATS]
# PART: main = without the look-ahead layer; ahead = only that layer, with rougher tables at both ends, as published separately; no-tail = with a setting the engine refuses
import sys, numpy as np
import gguf
from blocks import blocks, Formats
out,*how=sys.argv[1:]; part=next((x for x in how if x in('main','ahead','no-tail')),''); A='glm5-next'; rng=np.random.default_rng(5); formats=Formats(next((x for x in how if x!=part),''))
D,H,NL,V,LD,C,R,KM,VM,XH,XD,TOP=64,4,5,320,64,64,48,32,32,8,128,256
W=H*LD; FF,FX,NE,NU,LEAD=128,64,8,3,1; kinds=[0,0,1,0,1,1]
w=gguf.GGUFWriter(out,A); N=NL+(part!='main')
def add(n,x,t=None):
    ahead=n.startswith(f'blk.{NL}.')
    if part=='main' and ahead or part=='ahead' and not ahead and n.startswith('blk.'): return
    if part=='ahead' and not ahead and not t: x=np.round(x*4)/4
    w.add_tensor(n,x if t else x.astype(np.float32),raw_dtype=t)
u=lambda k,v: w.add_uint32(f'{A}.{k}',v); f=lambda k,v: w.add_float32(f'{A}.{k}',v)
def T(n,*sh,scale=1.0):
    if t:=None if 'conv1d' in n or 'ape' in n else formats.next(sh): add(n,blocks(rng,t,sh,scale),t)
    else: add(n,(rng.standard_normal(sh)*scale).astype(np.float32))
def norm(n,d): add(n,(1+0.3*rng.standard_normal(d)).astype(np.float32))
def bias(n,d,s=0.2): add(n,(s*rng.standard_normal(d)).astype(np.float32))
bs=list(range(33,127))+list(range(161,173))+list(range(174,256)); cs=bs[:]; k=0
for b in range(256):
    if b not in bs: bs.append(b); cs.append(256+k); k+=1
tok=[None]*256
for b,c in zip(bs,cs): tok[b]=chr(c)
tok+=['<|s%d|>'%i for i in range(V-256)]
for k_,v in {'context_length':4096,'embedding_length':D,'block_count':N,**({'nextn_predict_layers':1} if N>NL else {}),'feed_forward_length':FF,'attention.head_count':H,'attention.q_lora_rank':R,'attention.kv_lora_rank':C,'rope.dimension_count':0,'attention.key_length':C,'attention.value_length':C,
  'attention.key_length_mla':KM,'attention.value_length_mla':VM,'ssm.conv_kernel':4,'kda.head_dim':LD,'attention.indexer.head_count':XH,'attention.indexer.key_length':XD,'attention.indexer.top_k':TOP,'attention.indexer.kpool':4,'hyper_connection.count':4,'hyper_connection.sinkhorn_iterations':20,
  'expert_count':NE,'expert_used_count':NU,'expert_group_count':1,'expert_group_used_count':1,'expert_gating_func':2,'vocab_size':V,'expert_feed_forward_length':FX,'expert_shared_feed_forward_length':FX,'expert_shared_count':1,'leading_dense_block_count':LEAD}.items(): u(k_,v)
f('attention.layer_norm_rms_epsilon',1e-5); f('attention.layer_norm_epsilon',1e-6); f('kda.gate_lower_bound',-5.0); f('hyper_connection.epsilon',1e-6); f('expert_weights_scale',2.5); w.add_bool(A+'.expert_weights_norm',True)
w.add_array(A+'.attention.head_count_kv',kinds[:N]); w.add_array(A+'.swiglu_clamp_exp',[1.5]*N); w.add_array(A+'.swiglu_clamp_shexp',[1.5]*N); w.add_bool(A+'.attention.indexer.kpool_select_tail',part!='no-tail')
s=1/np.sqrt(D); T('token_embd.weight',V,D); norm('output_norm.weight',D); T('output.weight',V,D,scale=3*s)
for l in range(NL+1):
    b=f'blk.{l}.'; norm(b+'attn_norm.weight',D); norm(b+'ffn_norm.weight',D)
    if l<NL:
        for p in('attn','ffn'): T(b+f'hc_{p}_fn.weight',24,4*D,scale=s/2); bias(b+f'hc_{p}_base.weight',24,0.7); add(b+f'hc_{p}_scale.weight',np.array([0.9,1.1,1.7],np.float32))
    if kinds[l]==0:
        for n in 'qkv': T(b+f'attn_{n}.weight',W,D,scale=2*s); T(b+f'ssm_conv1d_{n}.weight',W,1,4,scale=0.6)
        T(b+'attn_output.weight',D,W,scale=2/np.sqrt(W)); T(b+'ssm_beta.weight',H,D,scale=2*s); T(b+'ssm_f_a.weight',LD,D,scale=2*s); T(b+'ssm_f_b.weight',W,LD,scale=2/np.sqrt(LD)); T(b+'ssm_g_a.weight',LD,D,scale=2*s); T(b+'ssm_g_b.weight',W,LD,scale=2/np.sqrt(LD))
        add(b+'ssm_a',-np.exp(0.5*rng.standard_normal(H)).astype(np.float32)); add(b+'ssm_dt.bias',(-3+rng.standard_normal(W)).astype(np.float32)); norm(b+'ssm_norm.weight',LD)
    else:
        T(b+'attn_q_a.weight',R,D,scale=2*s); norm(b+'attn_q_a_norm.weight',R); T(b+'attn_q_b.weight',H*KM,R,scale=2/np.sqrt(R)); T(b+'attn_kv_a_mqa.weight',C,D,scale=2*s); norm(b+'attn_kv_a_norm.weight',C)
        T(b+'attn_k_b.weight',H,C,KM,scale=1/np.sqrt(KM)); T(b+'attn_v_b.weight',H,VM,C,scale=1/np.sqrt(C)); T(b+'attn_output.weight',D,H*VM,scale=2/np.sqrt(H*VM))
        norm(b+'indexer.k_norm.weight',XD); bias(b+'indexer.k_norm.bias',XD); T(b+'indexer.proj.weight',XH,D,scale=s); T(b+'indexer.attn_k.weight',XD,D,scale=2*s); T(b+'indexer.attn_q_b.weight',XH*XD,R,scale=2/np.sqrt(R)); T(b+'indexer_compressor_gate.weight',XD,D,scale=2*s); T(b+'indexer_compressor_ape.weight',4,XD,scale=0.5)
    if l<LEAD: T(b+'ffn_gate.weight',FF,D,scale=2*s); T(b+'ffn_up.weight',FF,D,scale=2*s); T(b+'ffn_down.weight',D,FF,scale=2*s)
    else:
        T(b+'ffn_gate_inp.weight',NE,D,scale=2*s); bias(b+'exp_probs_b.bias',NE)
        T(b+'ffn_gate_exps.weight',NE,FX,D,scale=2*s); T(b+'ffn_up_exps.weight',NE,FX,D,scale=2*s); T(b+'ffn_down_exps.weight',NE,D,FX,scale=2*s)
        T(b+'ffn_gate_shexp.weight',FX,D,scale=2*s); T(b+'ffn_up_shexp.weight',FX,D,scale=2*s); T(b+'ffn_down_shexp.weight',D,FX,scale=2*s)
    if l==NL: T(b+'nextn.eh_proj.weight',D,2*D,scale=s); norm(b+'nextn.enorm.weight',D); norm(b+'nextn.hnorm.weight',D); norm(b+'nextn.shared_head_norm.weight',D)
w.add_tokenizer_model('gpt2'); w.add_tokenizer_pre('gpt-2'); w.add_token_list(tok); w.add_token_types([1]*256+[3]*(V-256)); w.add_token_merges(['a b']); w.add_eos_token_id(V-1); w.add_bos_token_id(V-2)
w.write_header_to_file(); w.write_kv_data_to_file(); w.write_tensors_to_file(); w.close()
