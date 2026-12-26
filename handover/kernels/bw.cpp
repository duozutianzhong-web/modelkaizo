// read bandwidth: pattern x threads x pages
#include <immintrin.h>
#include <sys/mman.h>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <vector>
#include <cstring>
#include <atomic>
static double now(){return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();}
int main(int c,char**v){ size_t n=size_t(640)<<20;
 for(int huge:{1,0}){ char*m=(char*)mmap(0,n+(2<<20),3,MAP_PRIVATE|MAP_ANONYMOUS,-1,0); char*p=(char*)(((size_t)m+(2<<20)-1)&~size_t((2<<20)-1)); madvise(p,n,huge?MADV_HUGEPAGE:MADV_NOHUGEPAGE); memset(p,1,n);
 const size_t E=1253376; const int cnt=n/E;
 for(int T:{1,2,4}) for(int mode=0;mode<7;mode++){ double best=0; for(int rep=0;rep<3;rep++){ std::atomic<int> next{0}; std::vector<std::thread> t; std::atomic<long> bytes{0}; double t0=now();
   for(int k=0;k<T;k++)t.emplace_back([&,k]{ __m512i a=_mm512_setzero_si512(); for(int j;(j=next++)<cnt/(T==1?3:1);){ const char*e=p+size_t(j*377%cnt)*E; const char* nx=p+size_t((j+1)*377%cnt)*E;
      if(mode==0) for(size_t i=0;i<E;i+=64)a=_mm512_xor_si512(a,_mm512_load_si512(e+i));
      else if(mode==1) for(size_t i=0;i<E;i+=64){_mm_prefetch(e+i+2048,_MM_HINT_T0);a=_mm512_xor_si512(a,_mm512_load_si512(e+i));}
      else if(mode==2) for(size_t i=0;i<E;i+=64){_mm_prefetch(e+i+12544,_MM_HINT_T0);a=_mm512_xor_si512(a,_mm512_load_si512(e+i));}
      else if(mode==3) for(size_t i=0;i<E;i+=64){_mm_prefetch(e+i+12544,_MM_HINT_T1);a=_mm512_xor_si512(a,_mm512_load_si512(e+i));}
      else if(mode==4) for(size_t i=0;i<E;i+=64){_mm_prefetch(e+i+32768,_MM_HINT_T1);_mm_prefetch(e+i+4096,_MM_HINT_T0);a=_mm512_xor_si512(a,_mm512_load_si512(e+i));}
      else if(mode==5) for(size_t i=0;i<E/4;i+=64)for(int s=0;s<4;s++)a=_mm512_xor_si512(a,_mm512_load_si512(e+s*(E/4/64*64)+i));
      else for(size_t i=0;i<E;i+=64){const size_t f=i+49152; _mm_prefetch(f<E?e+f:nx+f-E,_MM_HINT_T1);a=_mm512_xor_si512(a,_mm512_load_si512(e+i));}
      bytes+=E; } volatile long long s=_mm512_reduce_add_epi64(a);(void)s; }); for(auto&x:t)x.join(); best=std::max(best,bytes/(now()-t0)/1e9);} 
   const char*nm[]={"plain","T0 +2K","T0 +12.5K","T1 +12.5K","T1 +32K,T0 +4K","4 streams","T1 +48K to next expert"}; printf("%s T%d %-24s %.1f GB/s\n",huge?"huge ":"small",T,nm[mode],best);} munmap(m,n+(2<<20)); } }
