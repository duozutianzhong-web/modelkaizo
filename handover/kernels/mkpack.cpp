// a sparse model file: two layers with experts like those of Qwen4, weights all zero apart from the routers
#include "pack.cpp"
#include <random>
using namespace mk;
int main(int c,char**v){ PackDir d; d.texts["architecture"]="llama"; d.ints["layers"]={2}; d.ints["block_count"]={2}; d.ints["expert_count"]={256}; for(int i=0;i<16;i++)d.tokens.push_back("t"+std::to_string(i)); d.token_types.assign(16,1);
 File f; f.create(v[1]); uint64_t pos=kPage; std::mt19937 r(1); std::normal_distribution<float> nd;
 auto mat=[&](const std::string&n,Fmt fm,int nr,int nc,bool rnd){ PackMat m{}; m.fmt=fm;m.nr=m.rows=nr;m.nc=nc;m.bytes=qmat_bytes(fm,nr,nc);m.off=pos; if(rnd){ std::vector<uint16_t> b(m.bytes/2); for(auto&x:b){float g=nd(r)*0.05f;uint32_t u;std::memcpy(&u,&g,4);x=u>>16;} f.write_at(b.data(),m.bytes,pos);} d.mats[n]=m; pos=align_up(pos+m.bytes,kPage); };
 for(int l=0;l<2;l++){ std::string b="blk."+std::to_string(l)+"."; mat(b+"r",Fmt::BF,256,2048,true); mat(b+"sg",Fmt::K5,512,2048,false); mat(b+"su",Fmt::K5,512,2048,false); mat(b+"sd",Fmt::K5,2048,512,false); }
 d.experts.resize(2); for(int l=0;l<2;l++){ auto&E=d.experts[l]; uint64_t o=0; auto part=[&](int p,Fmt fm,uint32_t lut,int nr,int nc){ PackMat m{}; m.fmt=fm;m.lut=lut;m.nr=m.rows=nr;m.nc=nc;m.bytes=qmat_bytes(fm,nr,nc);m.off=o;o+=align_up(m.bytes,64);E.part[p]=m; }; part(0,Fmt::D3,0,512,2048); part(1,Fmt::D3,0,512,2048); if(l==0)part(2,Fmt::Y3,1,2048,512); else part(2,Fmt::N4,2,2048,512); const uint64_t sz=align_up(o,kPage); d.expert_bytes=std::max(d.expert_bytes,sz); E.off=pos; pos+=sz*256; }
 std::string dir=save(d); f.write_at(dir.data(),dir.size(),pos); uint64_t len=dir.size(); char h[24]; std::memcpy(h,kMagic,8); std::memcpy(h+8,&pos,8); std::memcpy(h+16,&len,8); f.write_at(h,24,0); }
