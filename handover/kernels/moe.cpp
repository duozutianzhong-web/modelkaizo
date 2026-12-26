// Model::moe on warm experts: ms per layer for 1, 2 and 3 tokens. moe MODEL SECONDS
#include "model.h"
#include <cstdio>
#include <random>
#include <algorithm>
using namespace mk;
struct B : Model { MoeRule R; MoeLayer L[2];
 B(const Options&o):Model(o){ R={2048,256,8,512}; open_weights(0,0,2); for(int l=0;l<2;l++){ std::string b="blk."+std::to_string(l)+"."; L[l].router=ws->mat(b+"r"); L[l].sg=ws->mat(b+"sg"); L[l].su=ws->mat(b+"su"); L[l].sd=ws->mat(b+"sd"); } }
 std::unique_ptr<State> new_state(const std::string&)override{return nullptr;} uint64_t state_bytes()const override{return 0;} void forward(State&,const int*,int,float*,int)override{} void accept(State&,int)override{} void save(State&,const std::string&)override{} void load(State&,const std::string&)override{}
 void run(int l,const float*x,int n,float*y){ moe(R,L[l],l,x,n,y); ws->tick(); } };
int main(int c,char**v){ Options o; o.path=v[1]; o.ram=uint64_t(800e6); o.threads=c>3?atoi(v[3]):4; B m(o); const double secs=atof(v[2]); std::mt19937 r(5); std::normal_distribution<float> nd; std::vector<float> X(256*2048),y(8*2048); for(auto&a:X)a=nd(r);
 // tokens that follow each other share some experts
 std::vector<float> x(8*2048); auto input=[&](int k,int n){ const float*b=&X[(k*37%256)*2048]; for(int t=0;t<n;t++){ const float*e=&X[((k*37+t*101+13)%256)*2048]; for(int i=0;i<2048;i++)x[t*2048+i]=0.75f*b[i]+0.66f*e[i]; } };
 for(int l=0;l<2;l++)for(int k=0;k<256;k++){input(k,3);m.run(l,x.data(),3,y.data());} // warm
 for(int n=1;n<=3;n++) for(int l=0;l<2;l++){ std::vector<double> t; m.ws->stats={}; const double end=now_s()+secs; for(int k=0;now_s()<end;k++){ input(k,n); const double t0=now_s(); m.run(l,x.data(),n,y.data()); t.push_back(now_s()-t0);} std::sort(t.begin(),t.end()); printf("%s tokens %d down %s: median %.0f us, best tenth %.0f us, %.1f experts, missed %llu\n",m.K.name,n,l?"N4":"Y3",t[t.size()/2]*1e6,t[t.size()/10]*1e6,double(m.ws->stats.hits+m.ws->stats.misses)/t.size(),(unsigned long long)m.ws->stats.misses); } }
