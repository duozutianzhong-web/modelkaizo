# Three long story orders (scenes/1.txt to 3.txt) with seeds 1 to 3 (or those named: 4,5,6), the settings a new page has: scenes.py PROGRAM OUT.json MODEL [RAM [SEEDS]]
# Keeps the texts as they stay in the conversation (written: with what was cut away again), the seconds to the first word and those of the whole answer. OUT.json goes on where it ended.
import json, os, subprocess, sys, tempfile, time
here = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, here); from tools import *
program, out, model = os.path.abspath(sys.argv[1]), sys.argv[2], sys.argv[3]; ram = sys.argv[4] if len(sys.argv) > 4 else '5'; seeds = [int(x) for x in (sys.argv[5] if len(sys.argv) > 5 else '1,2,3').split(',')]; done = json.load(open(out)) if os.path.exists(out) else []
def start(s):
    s.p = subprocess.Popen(s.how, stdout=s.said, stderr=s.said, env=s.env)
    while s.p.poll() is None:
        try: s.get('/api/status'); return
        except OSError: time.sleep(0.5)
    raise RuntimeError(s.words())
Server.start = start
with tempfile.TemporaryDirectory(ignore_cleanup_errors=True, dir=os.path.dirname(os.path.abspath(out))) as d:
    with Server(program, model, d, '--ram', ram, '--search', 'off', threads=4) as s:
        for seed in seeds:
            for order in (1, 2, 3):
                if any((x['order'], x['seed']) == (order, seed) for x in done): continue
                quiet(s, 900); events = []; first = None; t = time.time()
                for e in s.listen('/api/send', {'text': open(f'{here}/scenes/{order}.txt', encoding='utf-8').read(), 'options': {'effort': 'off', 'seed': seed, 'notes': False, 'one_script': False}}):
                    events.append(e); first = first or (round(time.time() - t, 1) if e['type'] == 'text' and e['delta'].strip() else None)
                a = Answer(events); done.append({'order': order, 'seed': seed, 'text': s.get('/api/chats/' + a.id)['messages'][-1]['text'], 'written': len(a.text), 'first': first, 'whole': round(time.time() - t, 1), 'end': a.done})
                json.dump(done, open(out, 'w'), ensure_ascii=False, indent=1); print(order, seed, len(done[-1]['text']), 'characters', first, 's to the first word', done[-1]['whole'], 's', flush=True)
