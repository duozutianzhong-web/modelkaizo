# A story is there, two faults of it are named, and it is wanted anew.
# anew.py first PROGRAM FOLDER MODEL [RAM]: writes the stories of scenes/1.txt to 3.txt that everything starts from, once. FOLDER keeps the conversations.
# anew.py again PROGRAM FOLDER MODEL OUT.json [RAM]: goes on from them with scenes/blame.json, seeds 1 to 3; OUT.json goes on where it ended.
import json, os, shutil, subprocess, sys, tempfile, time
here = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, here); from tools import *
way, program, folder, model, *rest = sys.argv[1:]; program, folder = os.path.abspath(program), os.path.abspath(folder); out = rest.pop(0) if way == 'again' else ''; ram = rest[0] if rest else '5'
def start(s):
    s.p = subprocess.Popen(s.how, stdout=s.said, stderr=s.said, env=s.env)
    while s.p.poll() is None:
        try: s.get('/api/status'); return
        except OSError: time.sleep(0.5)
    raise RuntimeError(s.words())
Server.start = start
def lines(t): return [x for x in (y.strip() for y in t.split('\n')) if len(x) > 9]
def send(s, id, text, seed):
    quiet(s, 900); events = []; first = None; t = time.time()
    for e in s.listen('/api/send', {'chat': id, 'text': text, 'options': {'effort': 'off', 'seed': seed, 'notes': False, 'one_script': False}}):
        events.append(e); first = first or (round(time.time() - t, 1) if e['type'] == 'text' and e['delta'].strip() else None)
    a = Answer(events); return a.id, {'text': s.get('/api/chats/' + a.id)['messages'][-1]['text'], 'first': first, 'whole': round(time.time() - t, 1), 'end': a.done, 'kinds': sorted({x['type'] for x in events})}
def server(d, me):
    s = Server(program, model, d, '--ram', ram, '--search', 'off', threads=4); s.me = me; return s
if way == 'first':
    os.makedirs(folder); me = secrets.token_hex(32); kept = {'me': me, 'chats': {}}
    with server(folder + '/chats', me) as s:
        for order in (1, 2, 3):
            id, a = send(s, '', open(f'{here}/scenes/{order}.txt', encoding='utf-8').read(), 1); kept['chats'][order] = {'id': id, **a}; print(order, len(a['text']), 'characters', a['first'], a['whole'], flush=True)
        quiet(s, 900)
    json.dump(kept, open(folder + '/first.json', 'w'), ensure_ascii=False, indent=1)
else:
    kept = json.load(open(folder + '/first.json')); blame = json.load(open(here + '/scenes/blame.json', encoding='utf-8')); done = json.load(open(out)) if os.path.exists(out) else []
    for seed in (1, 2, 3):
        if all(any((x['order'], x['seed']) == (int(o), seed) for x in done) for o in kept['chats']): continue
        with tempfile.TemporaryDirectory(ignore_cleanup_errors=True, dir=os.path.dirname(folder)) as d:
            shutil.copytree(folder + '/chats', d + '/chats')
            with server(d + '/chats', kept['me']) as s:
                for order, old in kept['chats'].items():
                    if any((x['order'], x['seed']) == (int(order), seed) for x in done): continue
                    _, said = send(s, old['id'], blame[order][0], seed); _, a = send(s, old['id'], blame[order][1], seed); was = set(lines(old['text'])); now = lines(a['text'])
                    done.append({'order': int(order), 'seed': seed, **a, 'said': said, 'kept': round(sum(len(x) for x in now if x in was) / max(1, sum(map(len, now))), 3)}); json.dump(done, open(out, 'w'), ensure_ascii=False, indent=1)
                    print(order, seed, len(a['text']), 'characters', a['first'], 's to the first word', a['whole'], 's,', done[-1]['kept'], 'taken over', flush=True)
