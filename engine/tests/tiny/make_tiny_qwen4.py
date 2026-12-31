# Random tiny Qwen4; called by make_tiny.py: make_tiny_qwen4.py OUT.gguf [KIND]
# KIND: float = all weights as float32; mixed = in the formats of the real model; many = mixed, with as
# many experts for a token as the real one, so that they can lie on a graphics card; crowd = many, with so many experts that long texts are read layer by layer on it although not all fit; eight = many, with matrices and experts in 8 bits; {...} = a model that writes what it is told: JSON that
# maps what the text ends with, the last thing written, a control token or a letter, to what is written next; of a list one by chance. Everything between
# embedding and output is then without effect, but is computed all the same.
import json, os, sys, numpy as np
import gguf
from gguf import GGMLQuantizationType as Q
from blocks import blocks
out=sys.argv[1]; kind=sys.argv[2] if len(sys.argv)>2 else 'float'; eight=kind=='eight'; crowd=kind=='crowd'; many=eight or crowd or kind=='many'; mixed=many or kind=='mixed'; script={a:b if type(b) is list else [b] for a,b in json.loads(kind).items()} if kind[0]=='{' else {}; A='qwen4exp'; rng=np.random.default_rng(11)
D=FF=256 if mixed else 64; VH=8 if mixed else 4
S,LOW,H,G,HD,KH,LD,XH,NE,NU=4,32,16,2,256,2,128,4,*((128,8) if crowd else (24,8) if many else (12,3)); W=S*D; layers=[1,1,0,1,0]; NL=len(layers); primes=[211,223,227,229]; NG=32
w=gguf.GGUFWriter(out,A)
u=lambda k,v: w.add_uint32(f'{A}.{k}',v)
bs=list(range(33,127))+list(range(161,173))+list(range(174,256)); cs=bs[:]; k=0
for b in range(256):
    if b not in bs: bs.append(b); cs.append(256+k); k+=1
letter=dict(zip(bs,map(chr,cs))); special=['<|endoftext|>','<|im_start|>','<|im_end|>','<think>','</think>','<tool_call>','</tool_call>']+['<|image_pad|>']*bool(script); special+=['<|s%d|>'%i for i in range(64-len(special))]
texts=sorted({t for l in script.values() for t in l}-set(special)); V=256+len(special)+len(texts)
tok=[letter[b] for b in range(256)]+special+[''.join(letter[b] for b in t.encode()) for t in texts]
def number(t): return special.index(t)+256 if t in special else texts.index(t)+256+len(special) if t in texts else t.encode()[-1]
def T(n,*shape,scale=1.0,t=None):
    if eight and t not in(None,Q.BF16): t=Q.Q8_0
    if mixed and t not in(None,Q.BF16): w.add_tensor(n+'.weight',blocks(rng,t,shape,scale),raw_dtype=t); return
    x=(rng.standard_normal(shape)*scale).astype(np.float32)
    if mixed and t: w.add_tensor(n+'.weight',gguf.quants.quantize(x,t),raw_dtype=t)
    else: w.add_tensor(n+'.weight',x)
def norm(n,d): w.add_tensor(n,(1+0.3*rng.standard_normal(d)).astype(np.float32))
for k_,v in {'context_length':65536,'embedding_length':D,'embedding_length_per_layer_input':NG,'block_count':NL+1,'nextn_predict_layers':1,'attention.head_count':H,'attention.head_count_kv':G,'attention.key_length':HD,'attention.value_length':HD,'rope.dimension_count':64,
  'attention.indexer.head_count':XH,'attention.indexer.key_length':LD,'attention.indexer.top_k':32,'hyper_connection.count':S,'hyper_connection.low_rank':LOW,'ssm.conv_kernel':4,'ssm.group_count':KH,'ssm.time_step_rank':VH,'ssm.state_size':LD,'ssm.inner_size':VH*LD,
  'expert_count':NE,'expert_used_count':NU,'expert_feed_forward_length':FF,'expert_shared_feed_forward_length':FF,'ple.ngram_size':3,'ple.heads_per_ngram':2,'ple.conv_kernel':4,'ple.eos_token_id':256}.items(): u(k_,v)
w.add_float32(A+'.attention.layer_norm_rms_epsilon',1e-6); w.add_float32(A+'.rope.freq_base',1e7)
for k_,v in {'attention.recurrent_layers':layers+[0],'attention.compress_ratios':[0 if x else 4 for x in layers]+[4],'ple.layers':[1],'ple.layer_multipliers':[23703573157769,20109073645365,8052911324071],'ple.head_vocab_sizes':primes,'ple.head_offsets':[sum(primes[:i]) for i in range(4)]}.items(): w.add_key_value(f'{A}.{k_}',v,gguf.GGUFValueType.ARRAY,gguf.GGUFValueType.INT64)
s=1/np.sqrt(D); end=0.0 if script else 1.0; x=rng.standard_normal((V,D)).astype(np.float32)
if script:
    x/=np.sqrt((x*x).mean(1,keepdims=True)); y=np.zeros((V,D),np.float32)
    for a,l in script.items():
        for b in l: y[number(b)]+=x[number(a)]*(80/D)
    w.add_tensor('token_embd.weight',x); w.add_tensor('output.weight',y); w.add_tensor('output_hc_norm.weight',np.ones(W,np.float32))
else: T('token_embd',V,D,t=Q.IQ4_NL); T('output',V,D,scale=3*s,t=Q.Q6_K); norm('output_hc_norm.weight',W)
T('output_hc_down',LOW,W,scale=end/np.sqrt(W),t=Q.Q8_0); T('output_hc_up',W,LOW,scale=end/np.sqrt(LOW),t=Q.Q8_0); T('per_layer_token_embd',sum(primes),NG,t=Q.IQ4_NL)
for l in range(NL+1):
    b=f'blk.{l}.'; ahead=l==NL; main=Q.Q4_K if ahead else Q.Q8_0
    for p in('attn','ffn'): norm(b+f'hc_{p}_norm.weight',W); T(b+f'hc_{p}_down_inject',LOW+S,W,scale=2/np.sqrt(W),t=main); T(b+f'hc_{p}_up',W,LOW,scale=2/np.sqrt(LOW),t=Q.Q8_0)
    if l<NL and layers[l]:
        c=(2*KH+VH)*LD; T(b+'attn_qkv_gate',c+VH*LD,D,scale=2*s,t=Q.Q4_K); T(b+'ssm_beta_alpha',2*VH,D,scale=2*s,t=Q.Q8_0); T(b+'ssm_out',D,VH*LD,scale=end*2/np.sqrt(VH*LD),t=Q.Q8_0)
        w.add_tensor(b+'ssm_a',-np.exp(0.5*rng.standard_normal(VH)).astype(np.float32)); w.add_tensor(b+'ssm_dt.bias',(-3+rng.standard_normal(VH)).astype(np.float32)); norm(b+'ssm_norm.weight',LD); T(b+'ssm_conv1d',c,1,4,scale=0.6)
    else:
        T(b+'attn_q',2*H*HD,D,scale=2*s,t=main); T(b+'attn_k',G*HD,D,scale=2*s,t=main); T(b+'attn_v',G*HD,D,scale=s,t=main); T(b+'attn_output',D,H*HD,scale=end*2/np.sqrt(H*HD),t=main)
        T(b+'indexer.q_proj',XH*LD,D,scale=2*s,t=Q.BF16); T(b+'indexer.k_proj',LD,D,scale=2*s,t=Q.BF16)
        for n,d in(('attn_q',HD),('attn_k',HD),('indexer.q',LD),('indexer.k',LD)): norm(b+n+'_norm.weight',d)
    T(b+'ffn_gate_inp',NE,D,scale=2*s,t=Q.BF16); T(b+'ffn_gate_inp_shexp',*[1]*(ahead and not script),D,scale=s)  # one row for the last layer, as some files have it; not in those with a script, which 1.1.0 has to open, too (start/install.py)
    for n,o,i in(('gate',FF,D),('up',FF,D),('down',D,FF)):
        e=end if n=='down' else 1; T(b+f'ffn_{n}_shexp',o,i,scale=e*2*s,t=Q.Q4_K); T(b+f'ffn_{n}_exps',NE,o,i,scale=e*2*s,t=Q.Q4_K if ahead else Q.IQ3_S if n=='down' else Q.IQ3_XXS)
    if l==1:
        T(b+'ple_key',W,4*NG,scale=2/np.sqrt(4*NG),t=Q.BF16); T(b+'ple_value',D,4*NG,scale=end*2/np.sqrt(4*NG),t=Q.BF16); T(b+'ple_conv1d',W,1,4,scale=0.3)
        for n in('key','query','conv'): norm(b+f'ple_norm_{n}.weight',W)
    if ahead: T(b+'nextn.eh_proj',D,2*D,scale=s,t=Q.Q4_K); norm(b+'nextn.enorm.weight',D); norm(b+'nextn.hnorm.weight',W); norm(b+'nextn.hc_head_norm.weight',W); T(b+'nextn.hc_head_down',LOW,W,scale=1/np.sqrt(W),t=Q.Q4_K); T(b+'nextn.hc_head_up',W,LOW,scale=1/np.sqrt(LOW),t=Q.Q8_0)
w.add_tokenizer_model('gpt2'); w.add_tokenizer_pre('gpt-2'); w.add_token_list(tok); w.add_token_types([1]*256+[3]*len(special)+[1]*len(texts)); w.add_token_merges(['a b']); w.add_eos_token_id(258); w.add_bos_token_id(256)
w.write_header_to_file(); w.write_kv_data_to_file(); w.write_tensors_to_file(); w.close()
