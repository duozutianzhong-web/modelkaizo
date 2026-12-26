import sys,re
want=[r'VPERMB \(ZMM, ZMM, ZMM\)',r'VPERMI2B \(ZMM',r'VPERMI2W \(ZMM, ZMM, ZMM',r'VPERMW \(ZMM, ZMM, ZMM',r'VPSHUFB \([YZ]MM, [YZ]MM, [YZ]MM\)',r'VGF2P8AFFINEQB \([YZ]MM, [YZ]MM, [YZ]MM, I8',r'VPDPBUSD(_VEX)? \([YZ]MM, [YZ]MM, ',r'\{?evex\}? ?VPDPBUSD',r'KMOVQ \(K, ',r'KMOVQ_K',r'VPMOVB2M \(K, ZMM',r'VPMOVM2B \(ZMM',r'VPTESTMB \(K, ZMM, ZMM\)',r'VPMULTISHIFTQB \(ZMM, ZMM, ZMM',r'VPTERNLOG[DQ] \(ZMM, ZMM, ZMM, I8',r'VPSUBB \(ZMM, K, ZMM, ZMM\)',r'VPADDB \(ZMM, K, ZMM, ZMM\)',r'VPADDB \(ZMM, ZMM, ZMM',r'VPBLENDMB',r'VPSRLW \(ZMM, ZMM, I8',r'TDPBUSD',r'TILELOADD ',r'VPSIGNB \(YMM, YMM, YMM\)',r'VPMADDUBSW \(YMM, YMM, YMM\)',r'VPBROADCASTD \(YMM, M32\)',r'VPBLENDD \(YMM, YMM, YMM',r'VPMADDWD \(YMM, YMM, YMM\)',r'VPCMPEQB \(YMM, YMM, YMM\)',r'VPABSB \(YMM, YMM\)',r'VPERMD \(YMM',r'VPUNPCKLBW \([YZ]MM, [YZ]MM, [YZ]MM\)',r'VPERM2I128',r'VCVTDQ2PS \(ZMM, ZMM\)',r'VPSRLVD',r'VPMOVZXBW \(ZMM, M256\)',r'VPSHLDVW \(ZMM, ZMM, ZMM',r'VPBLENDVB \(YMM']
rx=re.compile('|'.join(want)); arch={'ICL','ADL-P','ADL-E','ZEN2','ZEN3','ZEN4','SKX','HSW','SKL'}
cur=None;a=None;out={}
for line in sys.stdin.buffer:
    l=line.decode('utf8','replace')
    m=re.search(r'<instruction .*?string="([^"]*)"',l)
    if m: cur=m.group(1) if rx.search(m.group(1)) else None
    if cur is None: continue
    m=re.search(r'<architecture name="([^"]*)"',l)
    if m: a=m.group(1)
    if a in arch and '<measurement' in l:
        g=dict(re.findall(r'(\w+)="([^"]*)"',l)); out.setdefault(cur,{})[a]=(g.get('ports'),g.get('TP_loop') or g.get('TP_unrolled'),g.get('uops'))
    if a in arch and '<latency ' in l and cur in out and a in out[cur]:
        g=dict(re.findall(r'(\w+)="([^"]*)"',l)); out[cur][a]=out[cur][a]+(g.get('cycles') or g.get('max_cycles') or g.get('cycles_mem') or '',)
for k,v in out.items():
    print(k); 
    for a,x in v.items(): print('   ',a,'ports',x[0],'TP',x[1],'uops',x[2],'lat',','.join(x[3:]))
