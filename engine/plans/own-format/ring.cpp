// Search for the best way round a ring (layouts R2, R3, R4 in engine/src/qmat.h) and training of the table of 64, on made-up numbers. g++ -O3 -march=native -std=c++20 -include atomic -include string ring.cpp -lpthread
// error of trellises with p planes: window = 6-p bits of a 2-bit stream, p bits of the weight's own; ring of L steps. REF: 3 fresh + 3 before
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <random>
#include <vector>
#include <algorithm>
#include <thread>
using namespace std;
struct Tr{int k,S,W=6; int next(int w)const{return ref?(w&7):(w&(S-1));} bool ref=false; int p=0;
  // windows leaving state s: list
  void wins(int s,vector<int>&o)const{o.clear(); if(ref){for(int a=0;a<8;a++)o.push_back(a|s<<3);return;} for(int q=0;q<(1<<p);q++)for(int a=0;a<4;a++)o.push_back(a|s<<2|q<<(6-p));}};
Tr mk(int p){Tr t;t.p=p;t.k=2+p;t.S=1<<(4-p);return t;} Tr rf(){Tr t;t.ref=true;t.k=3;t.S=8;return t;}
static double enc(const Tr&t,const vector<vector<int>>&ws,const double*T,const float*x,int L,bool ring,int*out){ // best path
  double best=1e30; int S=t.S; static thread_local vector<int> from; from.resize(L*S); vector<int> cur(L);
  for(int s0=0;s0<(ring?S:1);s0++){ double J[16],K[16]; for(int s=0;s<S;s++)J[s]=ring?(s==s0?0:1e30):0;
    for(int i=0;i<L;i++){ for(int s=0;s<S;s++)K[s]=1e31; for(int s=0;s<S;s++) if(J[s]<1e29) for(int w:ws[s]){double d=x[i]-T[w],c=J[s]+d*d;int n=t.next(w);if(c<K[n]){K[n]=c;from[i*S+n]=w|s<<8;}} copy(K,K+S,J);}
    int e=ring?s0:int(min_element(J,J+S)-J); if(J[e]<best){best=J[e]; for(int i=L-1,s=e;i>=0;i--){int f=from[i*S+s];cur[i]=f&255;s=f>>8;} copy(cur.begin(),cur.end(),out);} }
  return best; }
int main(){ auto gen=[](int kind,int n,int seed){ mt19937 r(seed); normal_distribution<float> g; vector<float> x(n); for(int i=0;i<n;i++){x[i]=g(r); if(kind) { static const float a[3]={.6f,1.f,1.75f}; x[i]*=a[r()%3]/1.21f; } } return x; };
  struct Job{const char*n;Tr t;int L;bool ring,sym;int kind;}; vector<Job> js;
  js.push_back({"ref 3+3 free 256",rf(),256,false,false,0}); js.push_back({"ref 3+3 ring 32",rf(),32,true,false,0});
  for(int kind:{0,1}) for(int p=0;p<3;p++) for(int v=0;v<3;v++) js.push_back({v==0?"stream free 256":v==1?"stream ring 32":"ring 32 mirrored",mk(p),v?32:256,v>0,v==2,kind});
  vector<string> res(js.size()); auto run=[&](size_t j){ const Job&J=js[j]; vector<vector<int>> ws(J.t.S); for(int s=0;s<J.t.S;s++)J.t.wins(s,ws[s]); double bestE=9; vector<double> bT;
    const int n=32*1024; for(int tr=0;tr<14;tr++){ mt19937 r(100+tr); normal_distribution<double> g; vector<double> T(64); auto q=gen(J.kind,64,tr+7); sort(q.begin(),q.end());
      // each state's windows get evenly spread values
      vector<int> ps(J.t.S); for(int s=0;s<J.t.S;s++)ps[s]=s; shuffle(ps.begin(),ps.end(),r); int A=1<<J.t.k; for(int s=0;s<J.t.S;s++){vector<int> a(ws[s]); shuffle(a.begin(),a.end(),r); for(int i=0;i<A;i++)T[a[i]]=q[i*J.t.S+ps[s]];}
      auto mir=[&](vector<double>&a){ if(J.sym) for(int w=0;w<32;w++){double m=(a[w]-a[63-w])/2;a[w]=m;a[63-w]=-m;} }; mir(T);
      double e=0; for(int it=0;it<40;it++){ auto x=gen(J.kind,n,1000+it+tr*99); vector<double> sm(64),c(64); vector<int> o(J.L); e=0; for(int i=0;i+J.L<=n;i+=J.L){ e+=enc(J.t,ws,T.data(),&x[i],J.L,J.ring,o.data()); for(int k=0;k<J.L;k++){sm[o[k]]+=x[i+k];c[o[k]]++;} }
        if(J.sym) for(int w=0;w<32;w++){ double a=sm[w]-sm[63-w],b=c[w]+c[63-w]; sm[w]=a;sm[63-w]=-a;c[w]=c[63-w]=b; } for(int w=0;w<64;w++) T[w]=c[w]>0?sm[w]/c[w]:g(r); if(J.sym) for(int w=0;w<32;w++)T[63-w]=-T[w]; }
      auto x=gen(J.kind,2*n,5); vector<int> o(J.L); e=0; for(int i=0;i+J.L<=2*n;i+=J.L)e+=enc(J.t,ws,T.data(),&x[i],J.L,J.ring,o.data()); e/=2*n; if(e<bestE){bestE=e;bT=T;} }
    char b[200]; double m=0; for(double v:bT)m=max(m,fabs(v)); snprintf(b,200,"%s bits %d %-18s %.4f  largest %.2f",J.kind?"tails":"gauss",J.t.k,J.n,bestE,m); res[j]=b; };
  vector<thread> th; atomic_int nx{0}; for(int i=0;i<4;i++)th.emplace_back([&]{for(int j;(j=nx++)<(int)js.size();)run(j);}); for(auto&t:th)t.join(); for(auto&s:res)puts(s.c_str()); }
