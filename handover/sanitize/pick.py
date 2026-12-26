# pick.py FILE:REGEX ... : stages those hunks (without context) of the working tree's changes whose text matches; FILE alone: all of them
import re,subprocess,sys
def git(*a,**k): return subprocess.run(['git',*a],capture_output=True,text=True,check=True,**k).stdout
want=[(a.split(':',1)+['.'])[:2] for a in sys.argv[1:]]; out=''; used=set()
for f in sorted({w[0] for w in want}):
    d=git('diff','-U0','--',f); head,*hunks=re.split(r'(?m)^(?=@@ )',d); take=[]
    for h in hunks:
        for i,(g,r) in enumerate(want):
            if g==f and re.search(r,h): take.append(h); used.add(i); break
    if take: out+=head+''.join(take)
for i,w in enumerate(want):
    if i not in used: print('no hunk for',w)
subprocess.run(['git','apply','--cached','--unidiff-zero','-'],input=out,text=True,check=True); print(git('diff','--cached','--stat'))
