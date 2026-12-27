# Whether a new program may be published: gate.py NEW OLD MODEL.mkp [RAM in GB]. About 25 minutes with the real model on a computer that does nothing
# else. Both must write the same, chosen and drawn, with AVX2 alone as well, in chats with a file and a search too; then the new one has a conversation
# about a PDF, in which an answer is stopped and goes on. One table; what went wrong stands below it. A speed fails if it is over 3% lower in the middle
# and even the best round is slower than the worst of the old program.
import re, statistics
from tools import *
new, old, model = map(os.path.abspath, sys.argv[1:4]); ram = float(sys.argv[4]) if len(sys.argv) > 4 else 5; ctx = '1048576'; here = os.path.dirname(os.path.abspath(__file__)); wrong = []
class Quiet(Checks):  # keeps what went wrong for the end
    def __call__(s, ok, what, detail=''): s.bad += not ok; ok or wrong.append(f'{what}: {detail}'[:700]); return ok
check = Quiet()
prompts = {'text': '昔、小さな港町に時計を直す職人がいました。ある冬の朝、', 'code': 'def moving_average(values, width):\n    """Mean of every `width` neighbours."""\n'}
rows = ''.join(f'    "{n}": {{"seats": {k}, "price": {k * 35 + 120}, "open": True}},\n' for n, k in (('harbour', 4), ('garden', 6), ('library', 12), ('terrace', 8), ('cellar', 20), ('gallery', 16)))
prompts['copy'] = f'# rooms.py\nROOMS = {{\n{rows}}}\n\n# rooms.py again, with "price" renamed to "cost" and nothing else changed\nROOMS = {{\n'  # many tokens in each pass

def generate(program, ids, n, isa='', *more):  # tokens, speed, processor time of a token in ms, kernels
    code, text = run(program, 'eval', model, '--ids', ids, '--gen', n, '--ram', ram, '--ctx', ctx, *more, **({'MK_ISA': isa} if isa else {}))
    if code: raise RuntimeError(f'exit {code}\n{text}')
    last = lambda p: float(re.findall(p, text)[-1]); return written(text), last(r'tokens, ([\d.]+) tok/s'), last(r'([\d.]+) ms of processor time'), kernels(text)
def line(name, bad, text): print(f'{"FAIL" if check.bad > bad else "PASS"}  {name:27} {text}', flush=True)
def drawn(folder):  # nothing is timed, so both at once
    bad, sets = check.bad, set()
    for isa in ('', 'avx2'):
        for p in prompts:
            a, b = at_once([lambda q=q: generate(q, os.path.join(folder, p), 60, isa, '--temp', 1) for q in (new, old)]); check(a[0] == b[0] and a[3] == b[3], f'drawn {isa} {p}', [a, b]); sets.add(a[3])
    for p in prompts:  # nor do guesses change what is drawn, not even where words that were there count for less
        got = [generate(new, os.path.join(folder, p), 60, '', '--temp', 1, '--presence', 1.5, *more)[0] for more in ((), ('--most', 0, '--echo', 0), ('--always', 1))]; check(got[0] == got[1] == got[2], f'guesses {p}', got)
    line('drawn at temperature 1', bad, ' and '.join(sorted(sets)))
def speeds(folder, isa, n):
    bad, tell, load = check.bad, [], []
    for p in prompts:
        got = {new: [], old: []}
        for q in (old, new, new, old, old, new): got[q].append(generate(q, os.path.join(folder, p), n, isa))
        check(len({tuple(g[0]) for q in got for g in got[q]}) == 1, f'chosen {isa} {p} {n}: other tokens', {q: got[q][0][0] for q in got}); a, b = ([g[1] for g in got[q]] for q in (old, new)); x, y = map(statistics.median, (a, b))
        check(y >= 0.97 * x or max(b) >= min(a), f'speed {isa} {p} {n}', [a, b]); tell.append(f'{p} {x:.1f} > {y:.1f} ({(y / x - 1) * 100:+.0f}%)'); load.append(' > '.join(f'{statistics.median(g[2] for g in got[q]) / 10:.1f}' for q in (old, new)))
    line(f'{got[new][0][3]}, {n} tokens, tok/s', bad, ', '.join(tell)); print(f'{"":33} CPU s per 100 tokens: ' + ', '.join(load), flush=True)
def peak(s): return int(next(l for l in open(f'/proc/{s.p.pid}/status') if l.startswith('VmHWM')).split()[1]) * 1024 / 1e9
def words_of_pdf():
    reader, node = os.path.join(here, '..', '..', 'web', 'documents.js'), "import{readFileSync}from'node:fs';const[r,p]=process.argv.slice(1),{read}=await import('file://'+r);process.stdout.write((await read(new File([readFileSync(p)],'note.pdf'))).text)"
    return subprocess.run(['node', '--input-type=module', '-e', node, os.path.abspath(reader), os.path.join(here, 'documents', 'note.pdf')], capture_output=True, check=True).stdout.decode()
found = {'result': {'structuredContent': {'results': [{'url': 'https://example.org/kan', 'title': '湊時計店の案内', 'publish_date': '2026-11-02', 'excerpts': ['湊時計店は毎朝九時に開き、火曜日が休みです。電池の交換は九百円、修理の見積もりは無料です。']}]}}}
def service(folder):  # stands in for the search service
    curl = os.path.join(folder, 'curl'); open(curl, 'w').write(f'#!{sys.executable}\nimport sys\nsys.stdin.read(); print({json.dumps(found)!r}); print(200, end="")\n'); os.chmod(curl, 0o755)

# The same chats with either program: long ones, one after the other and back, with a file and a search.
def chats(program, folder, isa):
    text = open(os.path.join(here, '..', '..', 'README.md'), encoding='utf-8').read()[:6500]; got = {}
    with Server(program, model, os.path.join(folder, f'{isa}{program == new}'), '--ram', str(ram), '--ctx', ctx, threads=0, env={'PATH': folder + os.pathsep + os.environ['PATH'], **({'MK_ISA': isa} if isa else {})}) as s:
        def ask(id, text, most, temperature=0, effort='off', search=False, **q):
            e = list(s.listen('/api/send', {'chat': id, 'text': text, **q, 'options': {'temperature': temperature, 'seed': 7, 'max_tokens': most, 'effort': effort, 'search': search}})); m = s.get('/api/chats/' + id)['messages'][-1]
            got[f'{id} {text[:20]}'] = ['done' if any(x['type'] == 'done' for x in e) else 'broken off', m.get('think'), m['text'], json.dumps(m.get('steps'))]
        file = json.loads(s.ask('POST', '/api/files', {'name': 'long.txt', 'text': text})[1])['id']; look = dict(effort='low', search=True)
        ask('1-1', '灯台守の一日を短い物語にしてください。', 150, 1, new=True); ask('2-1', 'この文章の要点を三つ書いてください。', 100, new=True, files=[file]); ask('3-1', '湊時計店の休みは何曜日ですか。検索して調べてください。', 160, new=True, **look)
        ask('1-1', 'その続きを書いてください。', 100); ask('2-1', 'いちばん大切な点はどれですか。', 80); ask('3-1', '何時に開きますか。', 160, **look); return got, peak(s)

# Conversations with the real model. Every reply that was stopped must go on exactly as the one that was not.
def talk(folder):
    tags = re.compile(r'</?(think|tool_call|function|parameter|file)\b|<\|')
    with Server(new, model, os.path.join(folder, 'chats'), '--ram', str(ram), '--ctx', ctx, threads=0, env={'PATH': folder + os.pathsep + os.environ['PATH']}) as s:
        def send(what, id, text='', most=60, act=None, **q):  # the reply; act: called with every event
            options = {k: q.pop(k) for k in ('effort', 'search') if k in q}; e = []
            for x in s.listen('/api/send', {'chat': id, 'text': text, **q, 'options': {'temperature': 0, 'max_tokens': most, **options}}):
                e.append(x)
                if act: act(e)
            m = s.get('/api/chats/' + id)['messages'][-1]; check(any(x['type'] == 'done' for x in e) and not tags.search(m['text'] + m.get('think', '')), what, [e[-1], m]); return m
        def once(when, path, id):
            done = []
            def act(e):
                if not done and when(e): done.append(s.ask('POST', '/api/' + path, {'chat': id}))
            return act
        pieces = lambda kind, n: lambda e: sum(x['type'] == kind for x in e) >= n
        def same(what, id, whole, part):
            check(0 < part['tokens'] < whole['tokens'], what + ': it stopped', part); part = send(what + ': it goes on', id, most=whole['tokens'] - part['tokens'], more=True, **({'effort': 'low'} if 'think' in whole else {}))
            check([part.get(k) for k in ('think', 'text')] == [whole.get(k) for k in ('think', 'text')], what + ': as without the stop', [whole, part])
        text = words_of_pdf(); add = lambda: [json.loads(s.ask('POST', '/api/files', {'name': 'note.pdf', 'text': text})[1])['id']]
        ask = 'この会議で決まったことを一文で教えてください。'; a, b = (send('a question about a PDF', id, ask, new=True, files=add()) for id in ('1-1', '1-2')); check(a['text'] == b['text'] and ('二台' in a['text'] or '一割' in a['text']), 'it was read', [a, b])
        ask = '見積もりから購入まで、次にすることを詳しく書いてください。'; whole = send('a further question', '1-1', ask); same('stopped in its text', '1-2', whole, send('the same, stopped', '1-2', ask, act=once(pieces('text', 9), 'stop', '1-2')))
        ask = '時速六十キロの車と時速八十キロの車が、同時に同じ場所から同じ向きに出ました。二十キロ離れるのは何分後ですか。'; whole = send('a thought', '2-1', ask, 90, new=True, effort='low')
        part = send('the same, stopped', '2-2', ask, 90, once(pieces('think', 5), 'stop', '2-2'), new=True, effort='low'); check(part.get('think') and not part['text'], 'it stopped in the thought', part); same('stopped in its thought', '2-2', whole, part)
        m = send('answer now, in a thought', '2-3', ask, 120, once(pieces('think', 5), 'answer-now', '2-3'), new=True, effort='high'); check(m.get('hurried') and m['text'].strip(), 'the answer begins', m)
        m = send('answer now, after a search', '3-1', '湊時計店の休みは何曜日ですか。', 300, once(lambda e: e[-1]['type'] not in ('search', 'search_failed') and any(x['type'] == 'search' for x in e), 'answer-now', '3-1'), new=True, effort='low', search=True); check(m.get('searches') and '火曜' in m['text'], 'it says what was found', m)
        s.end(); s.start(); m = send('after a restart', '3-1', '電池の交換はいくらですか。', effort='off'); check('九百' in m['text'] or '900' in m['text'], 'it remembers', m)
        return peak(s)

start = time.time(); most = {new: [], old: []}
print(f'new {new}, old {old}; --ram {ram:g} --ctx {ctx}; old > new', flush=True)
with tempfile.TemporaryDirectory() as d:
    for name in prompts: open(os.path.join(d, name), 'w').write(subprocess.run([old, 'tokenize', model], input=prompts[name].encode(), capture_output=True, check=True).stdout.decode())
    check.attempt('drawn', lambda: drawn(d))
    for isa, n in (('', 60), ('', 200), ('avx2', 200)): check.attempt(f'speeds {isa} {n}', lambda: speeds(d, isa, n))
    bad = check.bad; service(d)
    def both(isa):
        a, b = at_once([lambda q=q: chats(q, d, isa) for q in (new, old)]); most[new].append(a[1]); most[old].append(b[1])
        for k in b[0]: check(a[0][k] == b[0][k] and a[0][k][0] == 'done', f'chat {isa} {k}', [b[0][k], a[0][k]])
    for isa in ('', 'avx2'): check.attempt('chats ' + isa, lambda: both(isa))
    line('chats: file, search, back', bad, 'the same texts' if check.bad == bad else 'see below'); bad = check.bad
    check.attempt('conversation', lambda: most[new].append(talk(d))); line('stop, go on, restart', bad, ''); bad = check.bad
    a, b = (max(most[q], default=99) for q in (old, new)); check(b <= ram * 1.1 and b <= a + 0.05, 'peak RSS', most); line('peak RSS in serve, GB', bad, f'{a:.2f} > {b:.2f}')
print(f'{"FAIL" if check.bad else "PASS"}  all, {(time.time() - start) / 60:.0f} minutes'); [print('  ' + w) for w in wrong[:8]]; sys.exit(check.bad > 0)
