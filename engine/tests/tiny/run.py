# End-to-end check without a real model: run.py PROGRAM
# Packs random tiny models, compares what they write with the tokens llama.cpp gave for the same files (expected.json), on every
# instruction set this machine has, and runs the engine's self-test on each.
import json, os, subprocess, sys, tempfile
here = os.path.dirname(os.path.abspath(__file__)); program = os.path.abspath(sys.argv[1]); known = json.load(open(os.path.join(here, 'expected.json'))); bad = 0
def run(*a, **env):
    r = subprocess.run([program, *a], capture_output=True, encoding='utf-8', errors='replace', env={**os.environ, **env}); return r.returncode, r.stdout + r.stderr
with tempfile.TemporaryDirectory() as d:
    ids = os.path.join(d, 'ids.txt'); open(ids, 'w').write(' '.join(map(str, known['prompt'])))
    for arch, want in known['models'].items():
        gguf, pack = (os.path.join(d, arch + e) for e in ('.gguf', '.mkp')); subprocess.run([sys.executable, os.path.join(here, 'make_tiny.py'), arch, gguf], check=True)
        code, text = run('pack', pack, gguf)
        if code: print(f'{arch}: packing failed\n{text}'); bad += 1; continue
        seen = set()
        for isa in ('avx512', 'avxvnni', 'avx2', 'scalar'):
            code, text = run('eval', pack, '--ids', ids, '--gen', str(len(want) + 1), '--ram', '1', '--ctx', '1024', MK_ISA=isa)
            got = [l.split()[1:len(want) + 1] for l in text.splitlines() if l.startswith('gen:')]; used = text.split('kernels ')[-1].split(',')[0]
            if used in seen: continue
            seen.add(used); ok = code == 0 and got and list(map(int, got[0])) == want; bad += not ok; print(f'{arch:12} {used:8} {"ok" if ok else "FAILED"}' + ('' if ok else f' (exit {code})\n{text}'), flush=True)
        code, text = run('selftest', pack, '--ids', ids, '--dir', d, '--ram', '1'); bad += code != 0; print(f'{arch:12} selftest {"ok" if code == 0 else "FAILED"}' + ('' if code == 0 else f' (exit {code})\n{text}'), flush=True)
sys.exit(bad != 0)
