# deep.py OUT.gguf LAYERS: the tiny Qwen4 with so many layers of attention (the real one has 10), so that the attention memory gets as many blocks as with a real one
import os, sys
tiny = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'engine', 'tests', 'tiny'); sys.path.insert(0, tiny); file = os.path.join(tiny, 'make_tiny_qwen4.py'); s = open(file, encoding='utf-8').read()
a = 'layers=[1,1,0,1,0]'; assert a in s; s = s.replace(a, 'layers=[1,1]+[0]*' + sys.argv[2]); sys.argv = [file, sys.argv[1]]
exec(compile(s, file, 'exec'), {'__name__': '__main__', '__file__': file})
