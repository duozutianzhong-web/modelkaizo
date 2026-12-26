#include "pack.h"
#include <cstdio>
#include <map>
using namespace mk;
int main(int c,char**v){ File f; f.open(v[1]); auto d=read_pack_dir(f); int l=0; std::string last; for(auto&e:d.experts){ char b[300]; snprintf(b,300,"gate %d %dx%d lut%u | up %d %dx%d lut%u| down %d %dx%d lut%u | bytes %llu", (int)e.part[0].fmt,e.part[0].rows,e.part[0].nc,e.part[0].lut,(int)e.part[1].fmt,e.part[1].rows,e.part[1].nc,e.part[1].lut,(int)e.part[2].fmt,e.part[2].rows,e.part[2].nc,e.part[2].lut,(unsigned long long)d.expert_size(l)); if(b!=last)printf("layer %d: %s\n",l,b); last=b; l++; }
 std::map<std::string,double> by; for(auto&[n,m]:d.mats){ size_t p=n.find(".",4); std::string k=n.rfind("blk.",0)==0?n.substr(p):n; char b[200]; snprintf(b,200,"%s fmt%d %dx%d",k.c_str(),(int)m.fmt,m.nr,m.nc); by[b]+=m.bytes/1e6; } for(auto&[k,x]:by)printf("%8.1f MB %s\n",x,k.c_str()); }
