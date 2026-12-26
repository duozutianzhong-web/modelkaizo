// pack_group: same bytes as before, and speed per type
#include "qmat.h"
#include <cstdio>
#include <random>
using namespace mk;
namespace mkold { void pack_group(uint32_t, const uint8_t*, size_t, int, int, uint8_t*, bool); }
int main(){ std::mt19937 r(1); const int nc=2048; int bad=0;
 for (uint32_t t : {G_Q4_0,G_Q5_0,G_Q8_0,G_Q3_K,G_Q4_K,G_Q5_K,G_Q6_K,G_Q2_K,G_IQ2_XXS,G_IQ2_XS,G_IQ2_S,G_IQ3_XXS,G_IQ4_NL,G_IQ3_S,G_IQ4_XS,G_BF16}) for (bool dense : {false,true}) {
  auto c=choose_format(t,dense); if (dense && c.fmt==choose_format(t).fmt) continue; auto gi=gtype_info(t); size_t rb=nc/gi.block*gi.bytes, st=group_layout(c.fmt,nc).stride; const int G=64; std::vector<uint8_t> in(rb*16*G); for(auto&b:in)b=r(); Buffer a(st*G), b(st*G);
  double v[2]; for (int k=0;k<2;k++){ double best=1e9; for(int rep=0;rep<7;rep++){ double t0=now_s(); for(int g=0;g<G;g++) (k?mk::pack_group:mkold::pack_group)(t,&in[g*16*rb],rb,16-(g==7)*5,nc,(k?b:a).p+g*st,dense); best=std::min(best,now_s()-t0);} v[k]=st*G/best/1e6; }
  bool same=!memcmp(a.p,b.p,st*G); bad+=!same; printf("%-8s dense %d  old %.0f  new %.0f MB/s per thread  %s\n",gtype_name(t),dense,v[0],v[1],same?"same":"DIFFERS"); } return bad; }
