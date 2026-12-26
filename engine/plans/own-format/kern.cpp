// Speed of a small bit-shift trellis as a matrix kernel, one thread. 64 bytes hold 8 rows x 32 weights of 2 bits; every weight is a table entry chosen by a window of W bits
// that starts 2 bits after that of the weight before. AVX-512: vpmultishiftqb + vpermb. AVX2: shift + pshufb. 3 bits: a plane of single bits more. Random weights; the sum is checked against plain code.
#include <immintrin.h>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
using namespace std; using u8=uint8_t; using u64=uint64_t;
static int8_t T[128]; static u8 TU[128];
static const int NC=2048; // inputs
struct In { alignas(64) int8_t x[NC]; alignas(64) int8_t p[NC]; float s[NC/64]; int sum[NC/64]; };   // p: for each 32 inputs the order j, 4+j, 8+j ... (j = 0..3)
static inline __m512i bc(const int8_t*p){ return _mm512_set1_epi64(*(const int64_t*)p); }
static inline __m256i bc2(const int8_t*p){ return _mm256_set1_epi64x(*(const int64_t*)p); }
// 512 bits
template<int N,bool THREE> void k512(const u8*w,int rows,const In*in,float*const*out,const float*sc,size_t stride){
    const __m512i t=_mm512_load_si512(TU); __m512i sh[4]; for(int j=0;j<4;j++) sh[j]=_mm512_set1_epi64(0x3830282018100800ull+0x0101010101010101ull*(2*j)); const __m512i b32=_mm512_set1_epi8(32),low=_mm512_set1_epi8(31); const __m512i one=_mm512_set1_epi16(1); (void)one;
    for(int r=0;r<rows;r+=8,w+=stride){ __m512 f[N]; for(auto&v:f) v=_mm512_setzero_ps(); const u8*q=w; const float*c=sc;
        for(int b=0;b<NC/64;b++){ __m512i a[N]; for(auto&v:a) v=_mm512_setzero_si512();
            for(int h=0;h<2;h++){ const __m512i x=_mm512_loadu_si512(q); if(THREE) _mm_prefetch((const char*)q+1536,_MM_HINT_T0); q+=64;
                for(int j=0;j<4;j++){ __m512i i=_mm512_multishift_epi64_epi8(sh[j],x);
                    if(THREE){ __mmask64 m=_cvtu64_mask64(*(const u64*)q); q+=8; i=_mm512_and_si512(i,low); i=_mm512_mask_add_epi8(i,m,i,b32); }
                    const __m512i v=_mm512_permutexvar_epi8(i,t); for(int n=0;n<N;n++) a[n]=_mm512_dpbusd_epi32(a[n],v,bc(in[n].p+b*64+h*32+j*8)); } }
            const __m512 s=_mm512_castpd_ps(_mm512_cvtepu32_pd(_mm256_loadu_si256((const __m256i*)c))); const __m512 ss=_mm512_permutexvar_ps(_mm512_setr_epi32(0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7),_mm512_castps256_ps512(_mm256_loadu_ps(c))); (void)s; c+=8;
            for(int n=0;n<N;n++) f[n]=_mm512_fmadd_ps(_mm512_cvtepi32_ps(_mm512_sub_epi32(a[n],_mm512_set1_epi32(0))),_mm512_mul_ps(ss,_mm512_set1_ps(in[n].s[b])),f[n]); }
        for(int n=0;n<N;n++){ alignas(64) float o[16]; _mm512_store_ps(o,f[n]); for(int k=0;k<8;k++) out[n][r+k]=o[2*k]+o[2*k+1]; } } }
// 256 bits; W = 4, 5 or 6; with THREE the single bit is the highest of the window
template<int N,int W,bool THREE,bool VNNI> void k256(const u8*w,int rows,const In*in,float*const*out,const float*sc,size_t stride){
    __m256i t[4]; for(int i=0;i<4;i++) t[i]=_mm256_broadcastsi128_si256(_mm_loadu_si128((const __m128i*)(TU+16*i))); const __m256i m=_mm256_set1_epi8(W==4?15:W==5?31:63),fif=_mm256_set1_epi8(15),one=_mm256_set1_epi16(1),bits=_mm256_set1_epi64x(0x8040201008040201ull);
    for(int r=0;r<rows;r+=8,w+=stride) for(int half=0;half<2;half++){ __m256 f[N]; for(auto&v:f) v=_mm256_setzero_ps(); const u8*q=w+half*32; const float*c=sc+half*4; const u8*pl=w+NC/32*64+half*4;
        for(int b=0;b<NC/64;b++){ __m256i a[N]; for(auto&v:a) v=_mm256_setzero_si256();
            for(int h=0;h<2;h++){ const __m256i x=_mm256_loadu_si256((const __m256i*)q); q+=64;
                for(int j=0;j<4;j++){ __m256i i=_mm256_srli_epi64(x,0); if(j==1) i=_mm256_srli_epi64(x,2); if(j==2) i=_mm256_srli_epi64(x,4); if(j==3) i=_mm256_srli_epi64(x,6); __m256i v;
                    const __m256i lo=_mm256_and_si256(i,fif);
                    if(THREE){ const __m256i e=_mm256_shuffle_epi8(_mm256_set1_epi32(*(const int*)pl),_mm256_setr_epi8(0,0,0,0,0,0,0,0,1,1,1,1,1,1,1,1,2,2,2,2,2,2,2,2,3,3,3,3,3,3,3,3)); pl+=8; const __m256i up=_mm256_cmpeq_epi8(_mm256_and_si256(e,bits),bits);
                        if(W==5) v=_mm256_blendv_epi8(_mm256_shuffle_epi8(t[0],lo),_mm256_shuffle_epi8(t[1],lo),up);
                        else { const __m256i h4=_mm256_slli_epi16(i,3); v=_mm256_blendv_epi8(_mm256_blendv_epi8(_mm256_shuffle_epi8(t[0],lo),_mm256_shuffle_epi8(t[1],lo),h4),_mm256_blendv_epi8(_mm256_shuffle_epi8(t[2],lo),_mm256_shuffle_epi8(t[3],lo),h4),up); } }
                    else if(W==4) v=_mm256_shuffle_epi8(t[0],lo);
                    else if(W==5) v=_mm256_blendv_epi8(_mm256_shuffle_epi8(t[0],lo),_mm256_shuffle_epi8(t[1],lo),_mm256_slli_epi16(i,3));
                    else { const __m256i h4=_mm256_slli_epi16(i,3),h5=_mm256_slli_epi16(i,2); v=_mm256_blendv_epi8(_mm256_blendv_epi8(_mm256_shuffle_epi8(t[0],lo),_mm256_shuffle_epi8(t[1],lo),h4),_mm256_blendv_epi8(_mm256_shuffle_epi8(t[2],lo),_mm256_shuffle_epi8(t[3],lo),h4),h5); }
                    for(int n=0;n<N;n++){ const __m256i y=bc2(in[n].p+b*64+h*32+j*8); if(VNNI) a[n]=_mm256_dpbusd_epi32(a[n],v,y); else a[n]=_mm256_add_epi32(a[n],_mm256_madd_epi16(_mm256_maddubs_epi16(v,y),one)); } } }
            const __m256 ss=_mm256_permutevar8x32_ps(_mm256_castps128_ps256(_mm_loadu_ps(c)),_mm256_setr_epi32(0,0,1,1,2,2,3,3)); c+=8;
            for(int n=0;n<N;n++) f[n]=_mm256_fmadd_ps(_mm256_cvtepi32_ps(a[n]),_mm256_mul_ps(ss,_mm256_set1_ps(in[n].s[b])),f[n]); }
        for(int n=0;n<N;n++){ alignas(32) float o[8]; _mm256_store_ps(o,f[n]); for(int k=0;k<4;k++) out[n][r+half*4+k]=o[2*k]+o[2*k+1]; } } }
static double now(){ return chrono::duration<double>(chrono::steady_clock::now().time_since_epoch()).count(); }
template<class F> double rate(F f,double weights,double sec){ f(); double t=now(),e; long n=0; do{ f(); n++; e=now()-t; }while(e<sec); return n*weights/e/1e9; }
int main(){
    srand(3); for(int i=0;i<128;i++){ T[i]=int8_t(rand()%127-63); TU[i]=u8(T[i]+64); }
    static In in[4]; for(auto&I:in){ for(int i=0;i<NC;i++) I.x[i]=int8_t(rand()%255-127); for(int b=0;b<NC/32;b++) for(int j=0;j<4;j++) for(int k=0;k<8;k++) I.p[b*32+j*8+k]=I.x[b*32+4*k+j]; for(int b=0;b<NC/64;b++) I.s[b]=1; }
    // widths: bytes per 8 rows
    const size_t s2=NC/32*64, s3=NC/32*96; vector<float> sc(8*(NC/64),1.f);
    for(size_t big:{size_t(0),size_t(1)}){ const int rows2=big?65536:512; const size_t bytes=size_t(rows2/8)*s3+64; u8*w=(u8*)aligned_alloc(64,(bytes+63)/64*64); for(size_t i=0;i+8<=bytes;i+=8){ u64 v=i*0x9E3779B97F4A7C15ull; v^=v>>29; v*=0xBF58476D1CE4E5B9ull; v^=v>>32; memcpy(w+i,&v,8);} 
        vector<float> o[4]; float*O[4]; for(int n=0;n<4;n++){ o[n].resize(rows2); O[n]=o[n].data(); }
        const double W0=double(rows2)*NC; const double sec=big?.25:.06;
        auto say=[&](const char*n,auto f1,auto f4,double bits){ const double a=rate(f1,W0,sec),b=rate(f4,4*W0,sec); printf("%-34s %s 1 input %6.1f G/s (%.1f GB/s), 4 inputs %6.1f G/s\n",n,big?"RAM  ":"cache",a,a*bits/8,b); };
        k512<1,false>(w,8,in,O,sc.data(),s2); { double e=0; for(int r=0;r<8;r++){ long s=0; for(int b=0;b<NC/32;b++){ u64 x; memcpy(&x,w+b*64+r*8,8); for(int i=0;i<32;i++){ u64 y=i?(x>>(2*i))|(x<<(64-2*i)):x; s+=long(T[y&63]+64)*in[0].x[b*32+i]; } } e+=abs(s-(double)o[0][r]); } printf("difference to plain code %.0f\n",e); }
        say("AVX-512 2 bits, 64 entries",[&]{k512<1,false>(w,rows2,in,O,sc.data(),s2);},[&]{k512<4,false>(w,rows2,in,O,sc.data(),s2);},2);
        say("AVX-512 3 bits, 64 entries",[&]{k512<1,true>(w,rows2,in,O,sc.data(),s3);},[&]{k512<4,true>(w,rows2,in,O,sc.data(),s3);},3);
        say("AVX2 2 bits, 16 entries",[&]{k256<1,4,false,false>(w,rows2,in,O,sc.data(),s2);},[&]{k256<4,4,false,false>(w,rows2,in,O,sc.data(),s2);},2);
        say("AVX2 2 bits, 32 entries",[&]{k256<1,5,false,false>(w,rows2,in,O,sc.data(),s2);},[&]{k256<4,5,false,false>(w,rows2,in,O,sc.data(),s2);},2);
        say("AVX2 2 bits, 64 entries",[&]{k256<1,6,false,false>(w,rows2,in,O,sc.data(),s2);},[&]{k256<4,6,false,false>(w,rows2,in,O,sc.data(),s2);},2);
        say("AVX2 3 bits, 32 entries",[&]{k256<1,5,true,false>(w,rows2,in,O,sc.data(),s3);},[&]{k256<4,5,true,false>(w,rows2,in,O,sc.data(),s3);},3);
        say("AVX2 3 bits, 64 entries",[&]{k256<1,6,true,false>(w,rows2,in,O,sc.data(),s3);},[&]{k256<4,6,true,false>(w,rows2,in,O,sc.data(),s3);},3);
        say("AVX2+VNNI 3 bits, 32 entries",[&]{k256<1,5,true,true>(w,rows2,in,O,sc.data(),s3);},[&]{k256<4,5,true,true>(w,rows2,in,O,sc.data(),s3);},3);
        free(w); }
}
