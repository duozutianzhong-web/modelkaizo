import subprocess,time
def rng(u,a,n):
    for t in range(4):
        b=subprocess.run(['curl','-sSL','-m','90','-r',f'{a}-{a+n-1}',u],capture_output=True).stdout
        if len(b)==n: return b
        print('retry',len(b),b[:80]); time.sleep(25)
    raise SystemExit('no data')
