# mid.py OUT.gguf MB: a random mixture-of-experts model of that size with sound scales
import sys, numpy as np, gguf
rng=np.random.default_rng(1); w=gguf.GGUFWriter(sys.argv[1],'qwen3moe'); mb=int(sys.argv[2]); A='qwen3moe'; T=gguf.GGMLQuantizationType
D,F,E=2048,512,32; one=E*F*D//256*98*2+E*F*D//256*110; L=max(1,round(mb*1e6/one))
for k,v in dict(context_length=4096,embedding_length=D,block_count=L,expert_count=E).items(): w.add_uint32(f'{A}.{k}',v)
w.add_tokenizer_model('gpt2'); w.add_token_list(['a','b']); w.add_eos_token_id(1)
def raw(n,t,*ne):
    bl,by=gguf.GGML_QUANT_SIZES[t]; shape=(*ne[:-1],ne[-1]//bl*by); w.add_tensor(n,rng.integers(0,256,shape,dtype=np.uint8)&0xBF,raw_shape=shape,raw_dtype=t)
raw('token_embd.weight',T.Q4_K,512,D); w.add_tensor('output_norm.weight',np.ones(D,np.float32))
for l in range(L):
    raw(f'blk.{l}.ffn_gate_exps.weight',T.IQ3_XXS,E,F,D); raw(f'blk.{l}.ffn_up_exps.weight',T.IQ3_XXS,E,F,D); raw(f'blk.{l}.ffn_down_exps.weight',T.IQ3_S,E,F,D)
w.write_header_to_file(); w.write_kv_data_to_file(); w.write_tensors_to_file(); w.close()
