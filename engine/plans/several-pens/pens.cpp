// pens SLOTS_LIGHT SLOTS_HEAVY COMP_FIRST COMP_MORE SET : replays the parts of SET with 1, 2, 4, 8 streams side by side; no guesses, exactly the recorded choices
#include <bits/stdc++.h>
using namespace std; const int L=40,E=256,K=L*E; bool heavy(int l){return(l>=16&&l<24)||l>=32;} double mb(int k){return heavy(k/E)?1.368064:1.253376;}
struct Text{ int prompt; vector<array<vector<int>,L>> w; };
struct Out{ double mb=0,missw=0,clean=0,passes=0,words=0; double wait[3]={0,0,0}, two[3]={0,0,0}; };
double A,B; double bw[3]={.75*3.4,.75*7,.75*14};
Out run(vector<Text>&T,int S,int c0,int c1,int fade,int pool){ // fade 0: counts fade per word (today), 1: per pass; pool: 0 = parts in fixed groups; 1 = of the 8 parts that are open always the S with the fewest missing experts (a bound: nobody knows that beforehand)
  int cap[2]={c0,c1}; vector<int> slot[2]; vector<char> in(K),pin(K); vector<array<double,2>> c(K,{0,0}); vector<double> seen(K,0); double now=0; Out o; const double t8=8,t128=128;
  auto pass=[&](vector<pair<int,vector<int>>>&rows,double adv,bool cnt){ // rows: text, words
    double W[3]={0,0,0},total=0; int n=0; for(auto&r:rows)n+=r.second.size(); vector<char> dirty(rows.size());
    for(int l=0;l<L;l++){ vector<int> need; for(size_t q=0;q<rows.size();q++) for(int j:rows[q].second) for(int k:T[rows[q].first].w[j][l]){ need.push_back(k); if(!in[k]) dirty[q]=1; } sort(need.begin(),need.end()); need.erase(unique(need.begin(),need.end()),need.end());
      const int h=heavy(l); auto&V=slot[h]; vector<int> miss; for(int k:need){ pin[k]=1; if(!in[k])miss.push_back(k); c[k][0]=c[k][0]*exp(-(now-seen[k])/t8)+1; c[k][1]=c[k][1]*exp(-(now-seen[k])/t128)+1; seen[k]=now; }
      int over=(int)V.size()+(int)miss.size()-cap[h]; if(over>0){ vector<pair<double,int>> q; for(int i=0;i<(int)V.size();i++){ int k=V[i]; if(pin[k])continue; double d=double((k/E-l+L)%L)/L; q.push_back({(c[k][0]*exp(-(now-seen[k])/t8)+.3*c[k][1]*exp(-(now-seen[k])/t128))*(2-d),i}); } over=min<int>(over,q.size()); nth_element(q.begin(),q.begin()+max(0,over-1),q.end()); vector<int> g; for(int i=0;i<over;i++)g.push_back(q[i].second); sort(g.rbegin(),g.rend()); for(int i:g){ in[V[i]]=0; V[i]=V.back(); V.pop_back(); } }
      double b=0; for(int k:miss){ V.push_back(k); in[k]=1; b+=mb(k); } for(int k:need)pin[k]=0; total+=b;
      const double busy=(16.6+6.0*(n-1))/L*(1-double(miss.size())/need.size()); if(b>0) for(int i=0;i<3;i++) W[i]+=max(0.0,.15+b/bw[i]-busy); }
    now+=adv; if(cnt){ o.mb+=total; o.words+=n; o.passes++; for(char d:dirty)o.clean+=!d; for(int i=0;i<3;i++){ o.wait[i]+=W[i]; o.two[i]+=max(2*(A+B*(n/2.0-1)), total/bw[i]+6)+0; } } };
  const int N=T.size(); // prompts first
  for(int i=0;i<N;i++){ vector<pair<int,vector<int>>> r(1); r[0].first=i; for(int j=0;j<T[i].prompt;j++)r[0].second.push_back(j); pass(r,T[i].prompt,false); }
  vector<int> at(N); for(int i=0;i<N;i++)at[i]=T[i].prompt;
  if(!pool) for(int g=0;g<N;g+=S) for(bool more=true;more;){ vector<pair<int,vector<int>>> r; for(int i=g;i<g+S;i++) if(at[i]<(int)T[i].w.size()) r.push_back({i,{at[i]++}}); more=!r.empty(); if(more) pass(r,fade?1:r.size(),true); }
  else for(;;){ vector<pair<int,int>> q; for(int i=0;i<N;i++) if(at[i]<(int)T[i].w.size()){ int m=0; for(int l=0;l<L;l++) for(int k:T[i].w[at[i]][l]) m+=!in[k]; q.push_back({m,i}); } if(q.empty())break; sort(q.begin(),q.end()); vector<pair<int,vector<int>>> r; for(int j=0;j<S&&j<(int)q.size();j++) r.push_back({q[j].second,{at[q[j].second]++}}); pass(r,r.size(),true); }
  return o; }
int main(int c,char**v){ int a=atoi(v[1]),b=atoi(v[2]); A=atof(v[3]);B=atof(v[4]); vector<Text> T; for(int i=0;i<8;i++){ string f=string(v[5])+"-"+to_string(i); ifstream p(f+".prompt"); int x,n=0; while(p>>x)n++; Text t; t.prompt=n; ifstream g(f+".need"); if(!g) break; string s; while(getline(g,s)){ istringstream q(s); int l; q>>l; if(!l)t.w.emplace_back(); while(q>>x)t.w.back()[l].push_back(l*E+x); } T.push_back(t); }
  if(T.size()<8){ printf("%s: only %zu parts\n",v[5],T.size()); return 1; } double g=0; { double m=0; for(int i=0;i<8;i++){ ifstream f(string(v[5])+"-"+to_string(i)+".log"); string s((istreambuf_iterator<char>(f)),{}); s=s.substr(s.rfind("generation:")); m+=atof(s.c_str()+s.rfind(' ',s.find(" MB read")-1)); } g=m/8; }
  for(int S:{1,2,4,8}) for(int m=0;m<3;m++){ if(m==2&&S==8)continue; if(m==1&&S==1)continue; Out o=run(T,S,a,b,m==1,m==2); double C=A+B*(S-1),p=o.passes; printf("%-9s S %d %-18s %6.1f MB/word %6.1f MB/pass  stream-passes without a miss %.3f | wait/pass 3.4: %5.1f 7: %5.1f 14: %5.1f | tok/s 3.4: %4.1f 7: %4.1f 14: %4.1f | in two halves that overlap %4.1f %4.1f %4.1f%s\n",v[5],S,m==0?"":m==1?"fading by pass":"best S of 8 (bound)",o.mb/o.words,o.mb/p,o.clean/o.words,o.wait[0]/p,o.wait[1]/p,o.wait[2]/p,1000*S/(C+o.wait[0]/p),1000*S/(C+o.wait[1]/p),1000*S/(C+o.wait[2]/p),1000*S/(o.two[0]/p),1000*S/(o.two[1]/p),1000*S/(o.two[2]/p),S==1&&!m?(" | engine with guesses at 5 GB: "+to_string(g).substr(0,5)+" MB/word").c_str():""); }
}
