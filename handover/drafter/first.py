from dr import *
if not os.path.exists(R+'init.pt'): prep(['test','tr'])
net=Net(torch.load(R+'init.pt')); cs=data(['test']); [v.requires_grad_(False) for v in net.p.values()]
print('published, own 32000 words only'); test(net,cs,covered_only=True,name='own'); print('published, other words mapped'); test(net,cs,name='published')
import resource; print('  peak RAM %.2f GB'%(resource.getrusage(resource.RUSAGE_SELF).ru_maxrss/1e6))
