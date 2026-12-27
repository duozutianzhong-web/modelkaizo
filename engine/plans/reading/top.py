import subprocess,bisect,collections,sys
s=sorted((int(a,16),n) for a,t,n in (l.split(' ',2) for l in subprocess.run(['nm','-C','--defined-only','wt-wait/build/modelkaizo'],capture_output=True,text=True).stdout.splitlines()) if t in 'tTwW'); K=[a for a,_ in s]; top=max(K)+100000
c=collections.Counter(); 
for l in open(sys.argv[1]):
    a=int(l,16); c[s[bisect.bisect(K,a)-1][1][:130] if K[0]<=a<top else 'system or library']+=1
n=sum(c.values()); print(n,'samples'); [print(f'{v/n*100:5.1f}%  {k}') for k,v in c.most_common(22)]
