# A random encoder for pictures, for the models of make_tiny_qwen4.py: make_tiny_vision.py OUT.gguf. It is small but has many layers, so that a large picture takes a while.
import sys, numpy as np
import gguf
D,H,F,L,P,O,SIDE=64,4,96,160,16,64,6; rng=np.random.default_rng(3); w=gguf.GGUFWriter(sys.argv[1],'clip'); w.add_string('clip.projector_type','qwen3vl_merger')
for k,v in {'embedding_length':D,'attention.head_count':H,'feed_forward_length':F,'block_count':L,'patch_size':P,'projection_dim':O,'spatial_merge_size':2,'image_size':96}.items(): w.add_uint32('clip.vision.'+k,v)
w.add_float32('clip.vision.attention.layer_norm_epsilon',1e-6)
for k in('mean','std'): w.add_array('clip.vision.image_'+k,[0.5]*3)
def T(n,*shape,scale,mid=0.0): w.add_tensor(n,(mid+scale*rng.standard_normal(shape)).astype(np.float32))
def both(n,o,i): T(n+'.weight',o,i,scale=1.5/np.sqrt(i)); T(n+'.bias',o,scale=0.1)
def norm(n): T(n+'.weight',D,scale=0.2,mid=1.0); T(n+'.bias',D,scale=0.1)
for n in('v.patch_embd.weight','v.patch_embd.weight.1'): T(n,D,3,P,P,scale=0.05)
T('v.patch_embd.bias',D,scale=0.1); T('v.position_embd.weight',SIDE*SIDE,D,scale=0.5); both('mm.0',4*D,4*D); both('mm.2',O,4*D); norm('v.post_ln')
for l in range(L):
    b=f'v.blk.{l}.'; norm(b+'ln1'); norm(b+'ln2'); both(b+'attn_qkv',3*D,D); both(b+'attn_out',D,D); both(b+'ffn_up',F,D); both(b+'ffn_down',D,F)
w.write_header_to_file(); w.write_kv_data_to_file(); w.write_tensors_to_file(); w.close()
