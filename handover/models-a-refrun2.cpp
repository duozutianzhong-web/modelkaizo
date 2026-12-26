// usage: refrun model.gguf ids.txt n_gen out.bin [threads]  -> logits of every prompt position, then greedy generation
#include "llama.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <chrono>
#include <vector>
#include <algorithm>
static double now(){return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();}
int main(int c,char**v){
  std::vector<llama_token> ids; {FILE*f=fopen(v[2],"r"); int t; while(fscanf(f,"%d",&t)==1) ids.push_back(t); fclose(f);}
  int ng=atoi(v[3]), th=c>5?atoi(v[5]):4;
  llama_backend_init();
  auto mp=llama_model_default_params(); mp.n_gpu_layers=0;
  llama_model_kv_override ov[2]{}; strcpy(ov[0].key,"tokenizer.ggml.pre"); ov[0].tag=LLAMA_KV_OVERRIDE_TYPE_STR; strcpy(ov[0].val_str,"qwen35");
  double t0=now(); auto*m=llama_model_load_from_file(v[1],mp); if(!m){puts("load failed");return 1;} printf("load %.1fs\n",now()-t0);
  auto cp=llama_context_default_params(); cp.n_ctx=std::max<int>(512,ids.size()+ng+8); cp.n_batch=cp.n_ctx; cp.n_ubatch=512; cp.flash_attn_type=LLAMA_FLASH_ATTN_TYPE_DISABLED; cp.n_threads=th; cp.n_threads_batch=th;
  auto*x=llama_init_from_model(m,cp); if(!x){puts("ctx failed");return 1;}
  int nv=llama_vocab_n_tokens(llama_model_get_vocab(m));
  auto b=llama_batch_init(ids.size(),0,1); b.n_tokens=ids.size();
  for(size_t i=0;i<ids.size();i++){b.token[i]=ids[i];b.pos[i]=i;b.n_seq_id[i]=1;b.seq_id[i][0]=0;b.logits[i]=1;}
  t0=now(); if(llama_decode(x,b)){puts("decode failed");return 1;} double d=now()-t0; printf("prompt %zu tokens %.2fs %.2f tok/s\n",ids.size(),d,ids.size()/d);
  FILE*o=fopen(v[4],"wb"); for(size_t i=0;i<ids.size();i++) fwrite(llama_get_logits_ith(x,i),4,nv,o); fclose(o);
  const float*l=llama_get_logits_ith(x,ids.size()-1); llama_token t=std::max_element(l,l+nv)-l; std::vector<double> ts; printf("gen:");
  for(int i=0;i<ng;i++){ printf(" %d",t); fflush(stdout); double s=now(); auto g=llama_batch_get_one(&t,1); if(llama_decode(x,g))return 1; ts.push_back(now()-s); l=llama_get_logits_ith(x,-1); t=std::max_element(l,l+nv)-l; }
  double sum=0; for(double q:ts)sum+=q; if(ng)printf("\ngen %d tokens %.2f tok/s\n",ng,ng/sum);
}
