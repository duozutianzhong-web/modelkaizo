# Whether a new program may be published: release.py NEW OLD MODEL.mkp [RAM in GB]. About five minutes with the real model on a computer that does
# nothing else. Both must write the same tokens, with AVX2 alone as well; then the new one has a conversation about a PDF, in which an answer is stopped and goes on.
import re, resource
from tools import *
new, old, model = map(os.path.abspath, sys.argv[1:4]); ram = float(sys.argv[4]) if len(sys.argv) > 4 else 5; check = Checks(); here = os.path.dirname(os.path.abspath(__file__))
prompts = {'text': '昔、小さな港町に時計を直す職人がいました。ある冬の朝、', 'code': 'def moving_average(values, width):\n    """Mean of every `width` neighbours."""\n'}
rows = ''.join(f'    "{n}": {{"seats": {k}, "price": {k * 35 + 120}, "open": True}},\n' for n, k in (('harbour', 4), ('garden', 6), ('library', 12), ('terrace', 8), ('cellar', 20), ('gallery', 16)))
prompts['copy'] = f'# rooms.py\nROOMS = {{\n{rows}}}\n\n# rooms.py again, with "price" renamed to "cost" and nothing else changed\nROOMS = {{\n'  # many tokens in each pass

def generate(program, ids, n=60, **env):  # tokens, speed, peak memory, processor time of all threads
    spent = lambda: sum(resource.getrusage(resource.RUSAGE_CHILDREN)[:2]); was = spent(); code, text = run(program, 'eval', model, '--ids', ids, '--gen', n, '--ram', ram, **env); cpu = spent() - was
    if code: raise RuntimeError(f'exit {code}\n{text}')
    last = lambda p: float(re.findall(p, text)[-1]); return written(text), last(r'tokens, ([\d.]+) tok/s'), last(r'peak RSS ([\d.]+) GB'), cpu, kernels(text)
load = {new: [], old: []}  # processor seconds for 100 tokens
def equal(name, folder):
    ids = os.path.join(folder, name); open(ids, 'w').write(subprocess.run([old, 'tokenize', model], input=prompts[name].encode(), capture_output=True, check=True).stdout.decode()); got = {new: [], old: []}
    for p in (old, new, new, old): got[p].append(generate(p, ids))
    check(len({tuple(g[0]) for p in got for g in got[p]}) == 1, f'{name}: the same tokens', got); two = {new: [], old: []}
    for p in (old, new, new, old): two[p].append(generate(p, ids, MK_ISA='avx2'))
    check(len({tuple(g[0]) for p in two for g in two[p]}) == 1 and all(g[4] == 'avx2' for p in two for g in two[p]), f'{name}: the same tokens with AVX2', two)
    for p in (old, new):
        load[p].append((min(g[3] for g in got[p]) - generate(p, ids, 2)[3]) / 58 * 100)  # without loading and reading
        print(f'       {"new" if p == new else "old"}: ' + ', '.join(f'{g[1]} tok/s' for g in got[p]) + f', with AVX2 ' + ', '.join(f'{g[1]} tok/s' for g in two[p]) + f'; peak RSS {max(g[2] for g in got[p])} GB')
    check(max(g[2] for g in got[new] + two[new]) <= ram * 1.1, f'{name}: memory within its budget')
def words_of_pdf():
    reader, node = os.path.join(here, '..', '..', 'web', 'documents.js'), "import{readFileSync}from'node:fs';const[r,p]=process.argv.slice(1),{read}=await import('file://'+r);process.stdout.write((await read(new File([readFileSync(p)],'note.pdf'))).text)"
    return subprocess.run(['node', '--input-type=module', '-e', node, os.path.abspath(reader), os.path.join(here, 'documents', 'note.pdf')], capture_output=True, check=True).stdout.decode()
found = {'result': {'structuredContent': {'results': [{'url': 'https://example.org/kan', 'title': '湊時計店の案内', 'publish_date': '2026-11-02', 'excerpts': ['湊時計店は毎朝九時に開き、火曜日が休みです。電池の交換は九百円、修理の見積もりは無料です。']}]}}}

# Conversations with the real model. Every reply that was stopped must go on exactly as the one that was not.
def talk(folder):
    curl = os.path.join(folder, 'curl'); open(curl, 'w').write(f'#!{sys.executable}\nimport sys\nsys.stdin.read(); print({json.dumps(found)!r}); print(200, end="")\n'); os.chmod(curl, 0o755)  # stands in for the search service
    tags = re.compile(r'</?(think|tool_call|function|parameter|file)\b|<\|')
    with Server(new, model, os.path.join(folder, 'chats'), '--ram', str(ram), '--ctx', '8192', threads=os.cpu_count(), env={'PATH': folder + os.pathsep + os.environ['PATH']}) as s:
        def send(what, id, text='', most=60, act=None, **q):  # the reply; act: called with every event
            options = {k: q.pop(k) for k in ('effort', 'search') if k in q}; e = []
            for x in s.listen('/api/send', {'chat': id, 'text': text, **q, 'options': {'temperature': 0, 'max_tokens': most, **options}}):
                e.append(x)
                if act: act(e)
            m = s.get('/api/chats/' + id)['messages'][-1]; check(e[-1]['type'] == 'done' and not tags.search(m['text'] + m.get('think', '')), what, [e[-1], m]); print('       ' + repr(m.get('think', '')[-90:]) + ' | ' + repr(m['text'][:160])); return m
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
start = time.time()
with tempfile.TemporaryDirectory() as d:
    for name in prompts: check.attempt(name, lambda: equal(name, d))
    check.attempt('conversation', lambda: talk(d))
print(f'{time.time() - start:.0f} s; CPU seconds for 100 tokens (' + ', '.join(prompts) + '): old ' + ' / '.join(f'{x:.1f}' for x in load[old]) + ', new ' + ' / '.join(f'{x:.1f}' for x in load[new]) + '; ' + (f'{check.bad} FAILED' if check.bad else 'all ok')); sys.exit(check.bad != 0)
