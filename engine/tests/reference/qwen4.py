# Every position of a long text in the makers' own implementation and in ours. By hand only: needs torch, transformers 5.27 or later, numpy and gguf.
# qwen4.py PROGRAM [TOKENS]: a tiny random model of Qwen4 in both. The program keeps its attention memory in 8 bits, so the reference is
# also run with that rounding: against this one hardly anything may be left, however long the text, and however it is cut into passes.
import os, random, sys, tempfile
import gguf, numpy as np, torch
import transformers.models.qwen4_moe.modeling_qwen4_moe as M
from transformers.models.qwen4_moe.configuration_qwen4_moe import Qwen4MoeTextConfig
sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from tools import *

def reference(path):  # the model with the weights of a GGUF file
    G = {}; r = gguf.GGUFReader(path)
    for t in r.tensors: G[t.name] = torch.from_numpy(np.array(gguf.quants.dequantize(t.data, t.tensor_type)).astype(np.float32).reshape(tuple(int(x) for x in reversed(t.shape))))
    f=lambda k:r.fields['qwen4exp.'+k].contents()
    D=f('embedding_length'); KH=f('ssm.group_count'); VH=f('ssm.time_step_rank'); LD=128; H=f('attention.head_count'); NE=f('expert_count'); FF=f('expert_feed_forward_length'); rec=f('attention.recurrent_layers')[:-1]; low=f('hyper_connection.low_rank'); V=G['token_embd.weight'].shape[0]
    c=Qwen4MoeTextConfig(vocab_size=V,hidden_size=D,num_hidden_layers=len(rec),num_attention_heads=H,num_key_value_heads=2,head_dim=256,linear_num_key_heads=KH,linear_num_value_heads=VH,moe_intermediate_size=FF,shared_expert_intermediate_size=FF,num_experts_per_tok=f('expert_used_count'),num_experts=NE,
      layer_types=['linear_attention' if x else 'indexed_attention' for x in rec],hc_count=4,hc_lowrank=low,ple_layer_ids=[2],ple_embed_dim=4*32,heads_per_ngram=2,ngram_size=3,ngram_vocab_size_base=211,indexer_n_heads=4,indexer_head_dim=128,indexer_budget=32,indexer_compress_ratio=4,output_gate_type='sigmoid',
      rms_norm_eps=1e-6,eos_token_id=256,pad_token_id=None,max_position_embeddings=65536,rope_parameters={'rope_type':'default','rope_theta':1e7,'partial_rotary_factor':0.25,'mrope_section':[11,11,10]},tie_word_embeddings=False)
    c._attn_implementation = 'eager'; m = M.Qwen4MoeForCausalLM(c).float().eval()
    S={}; order=[g*KH+k for k in range(KH) for g in range(VH//KH)]  # the file has the value heads by turns, the reference in groups
    def heads(x,n=1): return x.unflatten(0,(VH,-1))[order].flatten(0,1) if n else x[order]
    def hc(p,b,to):
        di=G[b+'_down_inject.weight']; S[to+'.hc_norm.weight']=G[b+'_norm.weight']-1; S[to+'.input_mix_weight_down.weight']=di[:low]; S[to+'.block_inject_weight.weight']=di[low:]; S[to+'.input_mix_weight_up.weight']=G[b+'_up.weight']
    S['model.embed_tokens.weight']=G['token_embd.weight']; S['lm_head.weight']=G['output.weight']
    S['model.hyper_connection_mixer.hc_norm.weight']=G['output_hc_norm.weight']-1; S['model.hyper_connection_mixer.input_mix_weight_down.weight']=G['output_hc_down.weight']; S['model.hyper_connection_mixer.input_mix_weight_up.weight']=G['output_hc_up.weight']
    for l,x in enumerate(rec):
        b=f'blk.{l}.'; p=f'model.layers.{l}.'
        hc(p,b+'hc_attn',p+'attn_hyper_connection'); hc(p,b+'hc_ffn',p+'mlp_hyper_connection')
        if x:
            q=G[b+'attn_qkv_gate.weight']; k=2*KH*LD; v=VH*LD; a=p+'linear_attn.'
            S[a+'in_proj_qkv.weight']=torch.cat([q[:k],heads(q[k:k+v])]); S[a+'in_proj_z.weight']=heads(q[k+v:]); ba=G[b+'ssm_beta_alpha.weight']; S[a+'in_proj_b.weight']=ba[:VH][order]; S[a+'in_proj_a.weight']=ba[VH:][order]
            w=G[b+'ssm_conv1d.weight'].reshape(-1,1,4); S[a+'conv1d.weight']=torch.cat([w[:k],heads(w[k:])]); S[a+'A_log']=torch.log(-G[b+'ssm_a'])[order]; S[a+'dt_bias']=G[b+'ssm_dt.bias'][order]; S[a+'norm.weight']=G[b+'ssm_norm.weight']; S[a+'out_proj.weight']=heads(G[b+'ssm_out.weight'].T).T
        else:
            a=p+'self_attn.'
            for n,o in(('q_proj','attn_q'),('k_proj','attn_k'),('v_proj','attn_v'),('o_proj','attn_output')): S[a+n+'.weight']=G[b+o+'.weight']
            S[a+'q_norm.weight']=G[b+'attn_q_norm.weight']-1; S[a+'k_norm.weight']=G[b+'attn_k_norm.weight']-1; S[a+'indexer.index_qk_proj.weight']=torch.cat([G[b+'indexer.q_proj.weight'],G[b+'indexer.k_proj.weight']]); S[a+'indexer.q_layernorm.weight']=G[b+'indexer.q_norm.weight']-1; S[a+'indexer.k_layernorm.weight']=G[b+'indexer.k_norm.weight']-1
        S[p+'mlp.gate.weight']=G[b+'ffn_gate_inp.weight']; S[p+'mlp.shared_expert_gate.weight']=G[b+'ffn_gate_inp_shexp.weight'].reshape(1,-1)
        for n in('gate','up','down'): S[p+f'mlp.shared_expert.{n}_proj.weight']=G[b+f'ffn_{n}_shexp.weight']
        S[p+'mlp.experts.gate_up_proj']=torch.cat([G[b+'ffn_gate_exps.weight'],G[b+'ffn_up_exps.weight']],1); S[p+'mlp.experts.down_proj']=G[b+'ffn_down_exps.weight']
        if l==1:
            a=p+'ple.'; S[a+'key_proj.weight']=G[b+'ple_key.weight']; S[a+'value_proj.weight']=G[b+'ple_value.weight']; S[a+'conv1d.weight']=G[b+'ple_conv1d.weight'].reshape(-1,1,4)
            for n in('key','query','conv'): S[a+f'norm_{n}.weight']=G[b+f'ple_norm_{n}.weight']-1
    # The tiny model has small tables for the n-grams; the reference works out those of the real one by itself.
    e = m.model.layers[1].ple.ple_embedding; name = 'model.layers.1.ple.ple_embedding.ngram_embedding.weight'; S[name] = torch.zeros_like(m.state_dict()[name]); t = G['per_layer_token_embd.weight']; S[name][:len(t)] = t
    left, unknown = m.load_state_dict(S, strict=False); assert not unknown and all('ple_embedding' in x for x in left), (left, unknown)
    for to, k in ((e.layer_multipliers, 'layer_multipliers'), (e.ngram_heads_vocab_sizes, 'head_vocab_sizes'), (e.ngram_heads_offsets, 'head_offsets')): to.copy_(torch.tensor(f('ple.' + k)))
    return m

def in8(x):  # as quantize8
    s = (x.abs().amax(-1, keepdim=True) / 127 * 1.0005).half().float(); return torch.where(s > 0, torch.clamp(torch.round(x / s.clamp_min(1e-30)), -127, 127) * s, 0 * x)
def rounded(m):  # keys and values, the keys of the index before and after they are turned, and its queries
    for l in m.model.layers:
        if not hasattr(l, 'self_attn'): continue
        a = l.self_attn; a.k_norm.register_forward_hook(lambda m, i, o: in8(o)); a.v_proj.register_forward_hook(lambda m, i, o, d=a.head_dim: in8(o.unflatten(-1, (-1, d))).flatten(-2))
        a.indexer.k_layernorm.register_forward_hook(lambda m, i, o: in8(o))
    turn = M.apply_rotary_pos_emb; M.apply_rotary_pos_emb = lambda *a, unsqueeze_dim=1, **k: in8(turn(*a, unsqueeze_dim=unsqueeze_dim, **k)) if unsqueeze_dim == 2 else turn(*a, unsqueeze_dim=unsqueeze_dim, **k)  # 2: only the index does so
def apart(a, b):
    p, q = (torch.log_softmax(x, -1) for x in (a, b)); kl = (p.exp() * (p - q)).sum(-1); return float((a - b).abs().amax(-1).median()), float((a.argmax(-1) == b.argmax(-1)).float().mean()), [float(x.mean()) for x in kl.chunk(5)]

program = os.path.abspath(sys.argv[1]); n = int(sys.argv[2]) if len(sys.argv) > 2 else 3000; r = random.Random(5); ids = []; check = Checks()
while len(ids) < n:  # with repetitions, and with ends of a text
    k = r.randrange(len(ids) + 1); ids += ids[k:k + r.randint(3, 30)] if r.random() < .3 else [r.choice([*range(5, 250), 256, 257, 258, 259]) for _ in range(r.randint(1, 20))]
del ids[n:]
with tempfile.TemporaryDirectory() as d:
    pack = make(program, d, 'm', 'qwen4exp', 'float'); at = os.path.join(d, 'ids'); open(at, 'w').write(' '.join(map(str, ids))); m = reference(os.path.join(d, 'm.gguf'))
    def of_makers():
        with torch.no_grad(): return m(input_ids=torch.tensor([ids]), use_cache=False).logits[0]
    exact = of_makers(); rounded(m); in_8 = of_makers()
    def show(what, x): gap, same, kl = x; return f'{what}: logits {gap:.4f} apart, the same best token {100 * same:.2f}%, KL along the text ' + ' '.join(f'{k:.1e}' for k in kl)
    print(show('the rounding alone', apart(exact, in_8)))
    for chunk in 256, 100, 7:
        out = os.path.join(d, 'out'); code, text = run(program, 'eval', pack, '--ids', at, '--logits', out, '--chunk', chunk, '--ram', 1, '--ctx', n + 64)
        if code: check(False, f'passes of {chunk}', text); continue
        ours = torch.from_numpy(np.fromfile(out, 'f4')).view(exact.shape); x = apart(in_8, ours); check(x[0] < 0.002 and x[1] > 0.99, show(f'passes of {chunk}', x), 'more than the rounding explains'); print(show('  against the exact one', apart(exact, ours)))
sys.exit(check.bad > 0)
