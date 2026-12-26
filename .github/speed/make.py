# make.py OUT.gguf: a model with experts as large as real ones, random weights
import os, re, runpy, sys, tempfile
tiny = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'engine', 'tests', 'tiny'); sys.path.insert(0, tiny); s = open(os.path.join(tiny, 'make_tiny.py'), encoding='utf-8').read()
for a, b in (('D,H,G,HD,FF,NL,V=64,4,2,16,128,5,320', 'D,H,G,HD,FF,NL,V=256,8,4,32,512,8,320'), ('ne,nu,fx=8,3,64*wide', 'ne,nu,fx=64,8,192*wide')): assert a in s, a; s = s.replace(a, b)
sys.argv = ['make_tiny.py', 'qwen3moe', sys.argv[1], 'Q4_K']; exec(compile(s, 'make_tiny.py', 'exec'), {'__name__': '__main__', '__file__': os.path.join(tiny, 'make_tiny.py')})
