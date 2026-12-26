# full.py MODEL.mkp FOLDER NAME=PROGRAM...: asks until the small disk that FOLDER lies on is full: what the user is told, and whether the answers before are still there after a new start
import os, shutil, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'engine', 'tests'))
from tools import *
for name, program in (a.split('=', 1) for a in sys.argv[3:]):
    folder = os.path.join(sys.argv[2], name); s = Server(os.path.abspath(program), sys.argv[1], folder, '--ctx', '4096', '--search', 'off'); id, i, said, texts = '', 0, '', []
    while i < 60 and not said:
        try:
            e = s.say(id, f'{i}: ' + ' '.join(f'w{k * i % 997}' for k in range(60)), max_tokens=60); id = e.id or id
            if e.done.get('type', 'done') != 'done': said = str(e.done)
            else: texts.append(e.text); i += 1
        except Exception as x: said = repr(x)
    s.end(); print(f'FULL {name}: {i} answers, then: {said[:300]}'); print('FULL   program:', ' | '.join(s.words().splitlines()[-3:])[:400])
    s.start()
    try: have = [m['text'] for m in s.get('/api/chats/' + id)['messages'] if m['role'] == 'assistant']; print(f'FULL   after a new start: {sum(a == b for a, b in zip(have, texts))} of {len(texts)} answers still there', flush=True)
    except Exception as x: print('FULL   after a new start:', repr(x)[:200], flush=True)
    s.end(); shutil.rmtree(folder, ignore_errors=True)
