import sys,os,re,json,collections; sys.path.insert(0,os.path.dirname(os.path.abspath(__file__))); import hdr,scan
V,R=scan.V,scan.R; by=collections.defaultdict(list)
for k,f in V.items(): by[k[0]].append((sum(s for _,s in f)/1e9,k[1]))
print(len(by),'repos')
for r in sorted(by,key=lambda r:-(R[r]['downloads'] or 0)): print(r,R[r]['downloads'],R[r]['gated'],len(by[r]),' '.join(f'{s:.0f}' for s,_ in sorted(by[r])))
