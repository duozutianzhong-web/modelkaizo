import sys, json, torch, numpy as np
from gguf import GGUFReader
torch.set_num_threads(1); torch.manual_seed(0)
from transformers.models.qwen4_moe.configuration_qwen4_moe import Qwen4MoeTextConfig
from transformers.models.qwen4_moe.modeling_qwen4_moe import Qwen4MoeTextModel
r=GGUFReader(sys.argv[1]); t={x.name:torch.tensor(np.array(x.data)) for x in r.tensors}; prompt=json.load(open(sys.argv[2]))['prompt']
D=64; V=t['output.weight'].shape[0]
c=Qwen4MoeTextConfig(vocab_size=V,hidden_size=D,num_hidden_layers=5,num_attention_heads=4,num_key_value_heads=2,max_position_embeddings=65536,rms_norm_eps=1e-6,head_dim=256,linear_num_key_heads=2,linear_num_value_heads=8,moe_intermediate_size=64,shared_expert_intermediate_size=64,num_experts_per_tok=3,num_experts=12,
  layer_types=['linear_attention','linear_attention','indexed_attention','linear_attention','indexed_attention'],eos_token_id=256,hc_count=4,hc_lowrank=32,ple_layer_ids=[2],ple_embed_dim=128,ngram_size=3,heads_per_ngram=2,ngram_vocab_size_base=211,make_ngram_vocab_size_divisible_by=1,split_ngram_parts=1,
  indexer_n_heads=4,indexer_kv_heads=1,indexer_head_dim=128,indexer_budget=32,indexer_compress_ratio=4,output_gate_type='sigmoid',rope_parameters={'rope_type':'default','rope_theta':1e7,'partial_rotary_factor':0.25,'mrope_section':[11,11,10]})
c._attn_implementation='eager'; c._experts_implementation='eager'
F64=len(sys.argv)>4; m=Qwen4MoeTextModel(c).eval(); sd={}
g=lambda n: t[n]
def hc(a,b,last=False):
    sd[a+'hc_norm.weight']=g(b+'_norm.weight')-1
    d=g((b+'_down_inject.weight') if not last else b+'_down.weight'); sd[a+'input_mix_weight_down.weight']=d[:32]; sd[a+'input_mix_weight_up.weight']=g(b+'_up.weight')
    if not last: sd[a+'block_inject_weight.weight']=d[32:]
sd['embed_tokens.weight']=g('token_embd.weight'); hc('hyper_connection_mixer.','output_hc',True)
for l in range(5):
    a,b=f'layers.{l}.',f'blk.{l}.'; hc(a+'attn_hyper_connection.',b+'hc_attn'); hc(a+'mlp_hyper_connection.',b+'hc_ffn')
    if c.layer_types[l]=='linear_attention':
        q=g(b+'attn_qkv_gate.weight'); n=12*128; sd[a+'linear_attn.in_proj_qkv.weight']=q[:n]; sd[a+'linear_attn.in_proj_z.weight']=q[n:]; q=g(b+'ssm_beta_alpha.weight'); sd[a+'linear_attn.in_proj_b.weight']=q[:8]; sd[a+"linear_attn.in_proj_a.weight"]=q[8:]
        sd[a+'linear_attn.out_proj.weight']=g(b+'ssm_out.weight'); sd[a+'linear_attn.A_log']=torch.log(-g(b+'ssm_a')); sd[a+'linear_attn.dt_bias']=g(b+'ssm_dt.bias'); sd[a+'linear_attn.norm.weight']=g(b+'ssm_norm.weight'); sd[a+'linear_attn.conv1d.weight']=g(b+'ssm_conv1d.weight').reshape(-1,1,4)
    else:
        for x,y in (('q_proj','attn_q'),('k_proj','attn_k'),('v_proj','attn_v'),('o_proj','attn_output')): sd[a+f'self_attn.{x}.weight']=g(b+y+'.weight')
        sd[a+'self_attn.q_norm.weight']=g(b+'attn_q_norm.weight')-1; sd[a+'self_attn.k_norm.weight']=g(b+'attn_k_norm.weight')-1
        sd[a+'self_attn.indexer.index_qk_proj.weight']=torch.cat([g(b+'indexer.q_proj.weight'),g(b+'indexer.k_proj.weight')]); sd[a+'self_attn.indexer.q_layernorm.weight']=g(b+'indexer.q_norm.weight')-1; sd[a+'self_attn.indexer.k_layernorm.weight']=g(b+'indexer.k_norm.weight')-1
    sd[a+'mlp.gate.weight']=g(b+'ffn_gate_inp.weight'); sd[a+'mlp.shared_expert_gate.weight']=g(b+'ffn_gate_inp_shexp.weight').reshape(1,-1)
    for x in ('gate','up','down'): sd[a+f'mlp.shared_expert.{x}_proj.weight']=g(b+f'ffn_{x}_shexp.weight')
    sd[a+'mlp.experts.gate_up_proj']=torch.cat([g(b+'ffn_gate_exps.weight'),g(b+'ffn_up_exps.weight')],1); sd[a+'mlp.experts.down_proj']=g(b+'ffn_down_exps.weight')
a,b='layers.1.ple.','blk.1.ple_'; sd[a+'key_proj.weight']=g(b+'key.weight'); sd[a+'value_proj.weight']=g(b+'value.weight'); sd[a+'conv1d.weight']=g(b+'conv1d.weight').reshape(-1,1,4)
for n in ('key','query','conv'): sd[a+f'norm_{n}.weight']=g(b+f'norm_{n}.weight')-1
sd[a+'ple_embedding.ngram_embedding.weight']=g('per_layer_token_embd.weight')
print(m.load_state_dict(sd,strict=False)); e=m.layers[1].ple.ple_embedding; print(e.head_vocab_sizes,e.head_offsets,e.layer_multipliers); e.layer_multipliers.copy_(torch.tensor([23703573157769,20109073645365,8052911324071]))
ids=list(prompt); out=[]; W=g('output.weight')
if F64: m=m.double(); W=W.double()
with torch.no_grad():
    for i in range(20):
        h=m(input_ids=torch.tensor([ids]),use_cache=False).last_hidden_state; lg=h[0,-1]@W.T; k=int(lg.argmax()); top=lg.topk(2).values; ids.append(k); out.append(k); print(k,'%.4f'%(top[0]-top[1]),flush=True)
print(json.dumps(out)); np.save(sys.argv[3],(h[0]@W.T).numpy())
