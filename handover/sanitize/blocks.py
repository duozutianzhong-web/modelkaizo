# Random matrices in the weight formats of GGUF files; gguf itself can only write the simplest of them.
import numpy as np, gguf
from gguf import GGMLQuantizationType as Q
def blocks(rng,t,shape,scale):  # t: a member of Q. The scales in the blocks are chosen so that the numbers spread by `scale`.
    n,size=gguf.GGML_QUANT_SIZES[t]; rows=int(np.prod(shape[:-1])); b=rng.integers(0,256,(rows,shape[-1]//n,size),dtype=np.uint8)
    d=1e-3*(1+rng.random(b.shape[:2])); low={Q.Q4_K:7.5,Q.Q5_K:15.5,Q.Q2_K:1.5}.get(t); at={Q.Q6_K:208,Q.Q3_K:108,Q.Q2_K:80}.get(t,0)
    def give(at,d): b[:,:,at:at+2]=d.astype('<f2').view(np.uint8).reshape(*d.shape,2)
    def give_all(): give(at,d); low and give(at+2,low*d)  # the lowest value, so that they lie around 0
    if t==Q.Q8_0: b[:,:,2:][b[:,:,2:]==128]=0
    give_all(); d*=scale/gguf.quants.dequantize(b.reshape(rows,-1),t).std(); give_all(); return b.reshape(*shape[:-1],-1)
class Formats:  # "Q4_K,IQ3_S": the matrices get these in turn, those that do not fit into their blocks stay float32
    def __init__(s,names): s.all=[Q[n] for n in names.split(',') if n]; s.at=0
    def next(s,shape):
        for i in range(len(s.all)):
            t=s.all[(s.at+i)%len(s.all)]
            if len(shape)>1 and shape[-1]%gguf.GGML_QUANT_SIZES[t][0]==0: s.at+=i+1; return t
