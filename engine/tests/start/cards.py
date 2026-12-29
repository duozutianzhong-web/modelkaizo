# A PC without a graphics card that computes: cards.py PROGRAM. Without a driver, and with one of no_card.cpp in the place of the real one.
# On Windows that place is the folder of the system, so this is done only on GitHub's machines, which are thrown away. Needs numpy and gguf.
import json, os, re, shutil, subprocess, sys, tempfile, time
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')); from tools import Checks, Server, free_port, make, run
program = os.path.abspath(sys.argv[1]); windows = os.name == 'nt'; check = Checks(); sys.stdout.reconfigure(encoding='utf-8'); source = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'no_card.cpp')
with tempfile.TemporaryDirectory(prefix='mk GPU 無し ', ignore_cleanup_errors=True) as d:
    name = 'vulkan-1.dll' if windows else 'libvulkan.so.1'; library = os.path.join(d, 'made', name); os.mkdir(os.path.dirname(library))
    subprocess.run(['clang-cl', '/nologo', '/LD', '/MT', source, '/Fe:' + name] if windows else ['c++', '-shared', '-fPIC', '-o', library, source], cwd=os.path.dirname(library), check=True)
    pack = make(program, d, 'tiny', 'llama'); ids = os.path.join(d, 'ids'); open(ids, 'w').write('1 2 3'); there = os.path.join(os.environ['SystemRoot'], 'System32', name) if windows else ''; loaded = os.path.join(d, 'loaded')
    def cards(p=program, **env): code, text = run(p, 'cards', LOADED=loaded, **env); return code, json.loads(text) if not code else text
    def says_so(what, why, asked=None, **env):  # asked: the reason when a card is asked for, if it is another one
        got = cards(**env); check(got == (0, {'cards': [], 'why': why}), f'{what}: no card, and why', got)
        code, text = run(program, 'eval', pack, '--ids', ids, '--gen', 1, '--ctx', 1024, '--gpu', 'on', **env); check(code == 1 and (asked or why) in text, f'{what}: --gpu on ends with the reason', [code, text])
        code, text = run(program, 'eval', pack, '--ids', ids, '--gen', 1, '--ctx', 1024, **env); check(code == 0, f'{what}: without it all is as always', text)
        with Server(program, pack, os.path.join(d, what), **({'env': env} if env else {})) as s: check(s.say(text='one').done['type'] == 'done', f'{what}: the chat answers', s.words())
        new = os.path.join(d, 'neu, ' + what); os.mkdir(new); log = os.path.join(new, 'log'); p = subprocess.Popen([program, 'start', '--new', '--data', new, '--port', str(free_port()), '--search', 'off', '--update', 'off'], stdin=subprocess.DEVNULL, stdout=open(log, 'wb'), stderr=subprocess.STDOUT, env={**{k: v for k, v in os.environ.items() if k != 'DISPLAY'}, **env}); text = ''
        for _ in range(600):
            text = open(log, encoding='utf-8', errors='replace').read()
            if '#code=' in text or p.poll() is not None: break
            time.sleep(0.1)
        check('モデルがありません' in text and re.search(r'http://127\.0\.0\.1:\d+/#code=\w+', text) and p.poll() is None, f'{what}: a first start opens the page', text); p.kill(); p.wait()
    if windows:
        beside = os.path.join(d, 'beside'); os.mkdir(beside); [shutil.copy(x, beside) for x in (program, library)]; got = cards(os.path.join(beside, os.path.basename(program))); check(got[0] == 0 and not os.path.exists(loaded), 'a library that lies beside the program is not loaded', got)
        if os.path.exists(there): print('left   a driver is installed here'); sys.exit(check.bad != 0)
        says_so('no driver', 'no Vulkan driver is installed')
        if not os.environ.get('GITHUB_ACTIONS'): print('left   a driver without a card: nothing is put into the system of a PC'); sys.exit(check.bad != 0)
        shutil.copy(library, there)
    place = {} if windows else {'LD_LIBRARY_PATH': os.path.dirname(library)}
    try:
        for how, why, asked in (('none', 'no graphics card with Vulkan 1.1', 'no graphics card with memory of its own'), ('refuses', 'no graphics card has a Vulkan driver', None), ('old', 'the Vulkan driver is older than 1.1', None)): says_so('a driver, ' + how, why, asked, NO_CARD=how, **place)
        check(os.path.exists(loaded), 'that driver was really asked'); code, text = cards(NO_CARD='breaks', **place); check(code not in (0, 1), 'a driver that breaks ends only the look for it', [code, text])
    finally:
        if windows: os.remove(there)
sys.exit(check.bad != 0)
