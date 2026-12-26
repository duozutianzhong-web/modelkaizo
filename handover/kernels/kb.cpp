// kb THREADS MB REPS FORMATS...: matmul on 1, 2, 3, 4 inputs, G weights/s and cycles at 2.75 GHz per 256 weights and thread; a hash of the results
#include "kernels.h"
#include "platform.h"
#include "threadpool.h"
#include <cstdio>
#include <cstdlib>
#include <random>
#include <algorithm>
using namespace mk;
struct Case{const char*n;Fmt f;uint32_t lut;int nc;}; 
int main(int c,char**v){ const int T=atoi(v[1]); const size_t total=size_t(atof(v[2])*1e6); const int reps=atoi(v[3]); const Kernels*K=getenv("MK_ISA")?kernels_by_name(getenv("MK_ISA")):supported_kernels()[0]; ThreadPool pool(T);
 const Case cs[]={{"D3",Fmt::D3,0,2048},{"Y3",Fmt::Y3,1,512},{"X3",Fmt::X3,0,2048},{"N4xxs",Fmt::N4,0,2048},{"N4iq3s",Fmt::N4,1,512},{"N4iq4",Fmt::N4,2,512},{"X2",Fmt::X2,3,2048},{"S4",Fmt::S4,3,2048},{"K2",Fmt::K2,0,2048},{"K5",Fmt::K5,0,2048},{"K6",Fmt::K6,0,2048},{"B8",Fmt::B8,0,2048},{"BF",Fmt::BF,0,2048}};
 for(auto&t:cs){ bool want=c<5; for(int i=4;i<c;i++)want|=!strcmp(v[i],t.n); if(!want)continue; std::mt19937 r(1); const auto L=group_layout(t.f,t.nc); const int G=std::max<int>(T*8,total/L.stride); Buffer b(L.stride*G); auto*w=(uint32_t*)b.p; for(size_t i=0;i<b.n/4;i++)w[i]=r();
  // sensible scales: half floats around 0.001, or bf16 near 1
  for(int g=0;g<G;g++){ uint8_t*p=b.p+L.stride*g; if(t.f==Fmt::BF){ for(int i=0;i<t.nc*16;i++){uint16_t h=uint16_t(0x3c00+(r()&0x83ff));std::memcpy(p+2*i,&h,2);} continue;} if(t.f==Fmt::B8){ for(size_t i=L.scales;i<L.d;i+=2){uint16_t h=0x1000+(r()&0x3ff);std::memcpy(p+i,&h,2);} continue;} for(size_t i=L.d;i<L.d+size_t(t.nc/256)*32*(L.dmin>L.d&&L.stride>L.dmin&&(t.f==Fmt::K5||t.f==Fmt::K2)?2:1);i+=2){uint16_t h=0x1000+(r()&0x3ff);std::memcpy(p+i,&h,2);} }
  std::vector<float> x(4*t.nc),out(size_t(4)*G*16); std::normal_distribution<float> nd; for(auto&f:x)f=nd(r); Buffer q(qinput_bytes(t.nc)*4); QInput in[4];
  for(int i=0;i<4;i++){ auto*p=q.p+qinput_bytes(t.nc)*i; auto*a=(int8_t*)p;auto*qp=a+align_up(t.nc,64);auto*sc=(float*)(qp+align_up(t.nc,64));auto*su=(int32_t*)((uint8_t*)sc+align_up(t.nc/32*4,64)); K->quantize(&x[i*t.nc],t.nc,a,qp,sc,su); in[i]={&x[i*t.nc],a,qp,sc,su}; }
  printf("%-7s %-7s",K->name,t.n); uint64_t h=0; for(int M=1;M<=4;M++){ std::vector<double> ts; const double w1=double(G)*16*t.nc; const int loops=std::max(1.0,(total<4e6?4e8:1)/w1/T); QMat m; m.fmt=t.f;m.lut=t.lut;m.nr=G*16;m.nc=t.nc;m.data=b.p;
   for(int rep=0;rep<reps;rep++){ const double t0=now_s(); pool.run([&](int k){ const int a=G*k/T,e=G*(k+1)/T; for(int l=0;l<loops;l++) for(int g=a;g<e;g+=32){ const int z=std::min(e,g+32); QMat mm=m; mm.next=e; K->matmul(mm,in,M,out.data()+size_t(g)*16,size_t(G)*16,g,z);} }); ts.push_back((now_s()-t0)/loops);} std::sort(ts.begin(),ts.end()); const double s=ts[ts.size()/4];
   for(size_t i=0;i<size_t(M)*G*16;i++){uint32_t u;std::memcpy(&u,&out[i],4);h=(h^u)*0x9E3779B97F4A7C15ull;h^=h>>29;} printf(" | %d: %5.1f G/s %5.1f cyc",M,w1*M/s/1e9,s*2.75e9*T/(w1/256)); } printf(" | %016llx\n",(unsigned long long)h); } }
