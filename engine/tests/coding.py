# The AI at work with the small PC: coding.py PROGRAM. PROGRAM is modelkaizo_bench, which runs everything on this computer instead (see bench_workshop.cpp).
# Tiny models that write what a script tells them: after one text always the same next one.
import os, sys, tempfile, threading, time
from tools import *
import notes
program = os.path.abspath(sys.argv[1]); check = Checks()
if sys.platform == 'win32' or not os.path.exists(program): print('needs modelkaizo_bench, which there is only on Linux'); sys.exit(77)
def calls(name, answer='できました。', **args):  # one call again and again, and `answer` once no more are possible
    text = f'\n<function={name}>\n' + '\n'.join(f'<parameter={k}>\n{v}\n</parameter>' for k, v in args.items()) + '\n</function>\n'
    return json.dumps({'\n': '一つ目\n二つ目', '一つ目\n二つ目': '\n</parameter>', '<think>': '</think>', '</think>': ['<tool_call>', answer], '<tool_call>': text, text: '</tool_call>', '</tool_call>': '<|im_end|>', answer: '<|im_end|>'})
def runs(a, kind='outcome'): return [x for x in a.events if x['type'] == kind]
def printed(a): return {''.join(x['delta'] for x in runs(a, 'ran') if x['n'] == n) for n in {x['n'] for x in runs(a, 'ran')}}  # of each run; it can come in pieces
ORDER = 'Pythonで3を出すプログラムを書いて。'
with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as d:
    pack = lambda name, script: make(program, d, name, 'qwen4exp', script)
    adds = pack('adds', calls('run_code', '実行して確認しました。', language='python', input='-', code="open('n.txt', 'a').write('x'); print(1 + 2, len(open('n.txt').read()))"))
    with Server(program, adds, os.path.join(d, 'a')) as s:
        a = send(s, text=ORDER, new=True, max_tokens=2000); r = runs(a); m = s.get('/api/chats/' + a.id)['messages'][-1]; steps = m['steps']
        check([x['code'] for x in r] == [0] * 5, 'it runs its code five times at most', r); check(''.join(x['delta'] for x in runs(a, 'ran')) == '3 1\n3 2\n3 3\n3 4\n3 5\n', 'the page sees the output, and a file stays for the next run', runs(a, 'ran'))
        check(a.text == '実行して確認しました。' and not m.get('stopped'), 'then it answers', a.text); check(len(steps) == 8 and steps[0]['run'][0]['out'] == '3 1\n' and 'Output:\n3 1' in steps[0]['result'] and 'last run' in steps[4]['result'] and 'NOT run' in steps[6]['result'], 'the outcome is what the PC says, and kept with the conversation', steps)
        quiet(s); check('work' in ' '.join(tree(os.path.join(d, 'a'))) and not odd(tree(os.path.join(d, 'a')), CHATS) and not any(b'xxxxx' in open(os.path.join(d, 'a', x), 'rb').read() for x in tree(os.path.join(d, 'a'))), 'the files lie sealed in the conversation', tree(os.path.join(d, 'a')))
        b = send(s, text='東京の人口は？', new=True, max_tokens=300); check(not runs(b) and 'steps' not in s.get('/api/chats/' + b.id)['messages'][-1], 'nothing of it for another question', b.events)
        c = send(s, a.id, 'もう一度実行して。', max_tokens=2000); check(''.join(x['delta'] for x in runs(c, 'ran')).startswith('3 6\n'), 'its files are there with the next question', runs(c, 'ran')); s.ask('DELETE', '/api/chats/' + a.id); quiet(s); check(not [x for x in tree(os.path.join(d, 'a')) if a.id in x], 'they are deleted with the conversation', tree(os.path.join(d, 'a')))
    with Server(program, adds, os.path.join(d, 'b'), env={'MK_BENCH': 'none'}) as s:
        a = send(s, text=ORDER, new=True, max_tokens=300); check(not runs(a, 'run'), 'without the PC nothing is run', a.events)
    with Server(program, adds, os.path.join(d, 'c'), env={'MK_BENCH': 'ask'}) as s:
        def answers(kind, **more):  # what the page does when it is asked
            l = []; id = ''
            for x in s.listen('/api/send', {'chat': '', 'text': ORDER, 'new': True, 'options': {'temperature': 0, 'max_tokens': 2000}}):
                l.append(x); id = x.get('id', id) if x['type'] == 'chat' else id
                if x['type'] == 'ask': kind or check(s.ask('POST', '/api/run/allow', {'chat': id, 'id': 'f' * 32, 'yes': True})[0] != 200, 'another question is not answered with this'); s.ask('POST', '/api/run/allow', {'chat': id, 'id': x['id'], 'yes': kind, **more})
            return Answer(l)
        a = answers(False); check(len(runs(a, 'ask')) == 1 and not runs(a, 'run') and 'print(1 + 2' in runs(a, 'ask')[0]['text'], 'he does not allow it: nothing is run, and he is not asked again', a.events); check('実行されていません' in a.text, 'an answer that claims a run is put right', a.text)
        a = answers(True); check(len(runs(a, 'ask')) == 5 == len(runs(a)), 'he is asked before every run', a.events); a = answers(True, always=True); check(len(runs(a, 'ask')) == 1 and len(runs(a)) == 5, 'or once for the whole conversation', a.events)
        b = send(s, a.id, 'もう一度実行して。', max_tokens=2000); check(not runs(b, 'ask') and len(runs(b)) == 5, 'which holds for its next question', b.events)
    helper = pack('helper', calls('write_file', path='tmp_old.py', text='print(1)'))
    with Server(program, helper, os.path.join(d, 'h')) as s:  # what the agent wrote only for trying
        a = send(s, text='xを出して。', new=True, agent=True, temperature=0); a = Answer(list(s.listen('/api/send', {'chat': a.id, 'more': True, 'options': {'agent': True, 'temperature': 0}}))) if a.done.get('agent') == 'ask' else a
        gone = [x.get('gone') for x in runs(a) if x.get('gone')]; check(any('tmp_old.py' in x.get('made', []) for x in runs(a)) and gone == [['tmp_old.py']] and not s.get(f'/api/chats/{a.id}/work')['files'], 'what is only for trying is gone at the end, and the page is told', runs(a))
    says = 'Let me fix the relay design and run the tests.\n'; tells = pack('tells', json.dumps({'</think>': says, says: '<|im_end|>'}))
    with Server(program, tells, os.path.join(d, 't')) as s:  # it says what it will do, and does nothing
        a = send(s, text=ORDER, new=True, max_tokens=600); cut = runs(a, 'cut'); check([x['text'] for x in cut] == [says] * 2 and a.text.strip().startswith(says.strip()) and not a.done['stopped'], 'who only says what comes next is told to do it, twice at most', a.events)
        a = send(s, text='東京の人口は？', new=True, max_tokens=300); check(not runs(a, 'cut'), 'not for another question', a.events)
    ends = pack('ends', calls('run_code', says * 3, language='python', input='-', code='print(3)'))
    with Server(program, ends, os.path.join(d, 'z')) as s:  # nothing can be run any more, and it goes on saying that it will
        a = send(s, text=ORDER, new=True, max_tokens=2000); m = s.get('/api/chats/' + a.id)['messages'][-1]; check(len(runs(a)) == 5 and 'もう道具を呼び出せない' in m['steps'][6]['result'] and len(runs(a, 'cut')) == 2 and m['text'].count('Let me fix') == 3, 'after its last run it is told to write the report, and what it only announces is taken back', a.events)
    dates = pack('dates', calls('run_code', '5月4日（月）です。', language='python', input='-', code="print('2031-05-04 (日)')"))
    with Server(program, dates, os.path.join(d, 'y')) as s:  # what its program printed is known better than what it writes
        a = send(s, text=ORDER, new=True, max_tokens=2000); check(a.text.strip().startswith('5月4日（日）です。'), 'a weekday that its own program showed otherwise is put right', a.text)
    boast = '試した結果、答えは7でした。\n'; more = 'コードはこうです。\n'; dream = pack('dream', json.dumps({'</think>': boast, boast: more, more: '<|im_end|>'}))
    with Server(program, dream, os.path.join(d, 'w')) as s:  # it tells of an outcome, and nothing was run
        a = send(s, text=ORDER, new=True, max_tokens=300); cut = runs(a, 'cut'); check(len(cut) == 1 and cut[0]['text'] == boast and boast.strip() in a.text and '実行されていません' in a.text, 'a claim before any run is taken back at once, and it is asked to run the code; only once', a.events)
        kept = s.get('/api/chats/' + a.id)['messages'][-1]['text']; check(kept.count('試した結果') == 1, 'what was taken back is not kept', kept); a = send(s, text='東京の人口は？', new=True, max_tokens=300); check(not runs(a, 'cut'), 'not for another question', a.events)
    boast = '`/work/a/` の改善完了。7ファイルを作成しました。\n'; dream = pack('files', json.dumps({'</think>': boast, boast: more, more: '<|im_end|>'}))
    with Server(program, dream, os.path.join(d, 'f')) as s:  # it reports files, and none was written
        a = send(s, text=ORDER, new=True, max_tokens=300); cut = runs(a, 'cut'); check(len(cut) == 1 and cut[0]['text'] == boast and 'ファイルは1つも作られていません' in a.text, 'files that were never written are taken back at once, and it is told to write them; only once', a.events)
    shows = '### `conf/a.yml`\n```yaml\na: 1\n```\n'; only = pack('shows', json.dumps({'</think>': shows, shows: more, more: '<|im_end|>'}))
    with Server(program, only, os.path.join(d, 'b')) as s:  # it shows a file, and writes none
        a = send(s, text='設定ファイルを作って。', new=True, max_tokens=300); l = s.get(f'/api/chats/{a.id}/work')['files']; check([(f['path'], f['size']) for f in l] == [('conf/a.yml', 5)] and [x['made'] for x in runs(a)] == [['conf/a.yml']] and s.get('/api/chats/' + a.id)['messages'][-1]['steps'][-1]['run'][0]['made'] == ['conf/a.yml'], 'a file that is only shown under its name is there as a file, too', a.events)
        a = send(s, text='設定ファイルとは？', new=True, max_tokens=300); check(not s.get(f'/api/chats/{a.id}/work')['files'], 'not if nothing was to be made', a.events)
    says = 'ファイルを作成します。\n'; body = 'a.txt\n</parameter>\n<parameter=text>\nx = 1\n</parameter>\n</function>\n'; does = pack('does', json.dumps({'</think>': says, says: '<|im_end|>', '\n': body, body: '</tool_call>', '</tool_call>': '<|im_end|>'}))
    with Server(program, does, os.path.join(d, 'o')) as s:  # it says that it makes the files now, and would end there
        a = send(s, text='設定ファイルを作って。', new=True, max_tokens=300); m = s.get('/api/chats/' + a.id)['messages'][-1]; check([(f['path'], f['size']) for f in s.get(f'/api/chats/{a.id}/work')['files']] == [('a.txt', 6)] and m['steps'][0]['text'].strip() == says.strip() and not runs(a, 'cut'), 'the first file is begun for it, behind what it said', a.events)
        a = send(s, a.id, '進めろ', max_tokens=300); check(len(runs(a)) == 1, 'so it is when he only says that it is to go on', a.events)
    left = '目標に合わせるには、a.txt に説明を追加する必要があります。\nファイルを作成します。\n'; opens = pack('opens', json.dumps({'</think>': left, left: '<|im_end|>', '\n': body, body: '</tool_call>', '</tool_call>': '<|im_end|>'}))
    with Server(program, opens, os.path.join(d, 'e')) as s:  # it wrote a file, and says what would still have to be written
        a = send(s, text='設定ファイルを作って。', new=True, max_tokens=600); check([x['text'].strip() for x in runs(a, 'cut')] == [left.strip()] and '必要があります' in a.text and len(runs(a)) == 1, 'what it could write itself is not left to him; it is told so once', a.events)
    wrong = 'a.md\n</parameter>\n<parameter=text>\nssh -N -R 25565:localhost:25565 a@vps\n</parameter>\n</function>\n'; first = pack('wrong', json.dumps({'</think>': says, says: '<|im_end|>', '\n': wrong, wrong: '</tool_call>', '</tool_call>': '<|im_end|>'}))
    with Server(program, first, os.path.join(d, 'u')) as s:  # what was found wrong in the file is left as it is
        a = send(s, text='設定ファイルを作って。', new=True, max_tokens=600); check(s.get(f'/api/chats/{a.id}/work')['files'][0]['path'] == 'a.md' and [x['text'].strip() for x in runs(a, 'cut')].count(says.strip()) <= 1 and says.strip() in a.text, 'what is still wrong in a file is said once more, and the answer still comes', a.events)
        s.end(); s.how[2] = pack('done', json.dumps({'</think>': 'できました。', 'できました。': '<|im_end|>'})); s.start(); b = send(s, a.id, '進めろ', max_tokens=600); check([x['text'] for x in runs(b, 'cut')] == ['できました。'] and b.text.endswith('できました。'), 'nor is it forgotten when he only says that it is to go on', b.events)
        b = send(s, a.id, 'ありがとう。', max_tokens=600); check(not runs(b, 'cut'), 'another question is just answered', b.events)
    turns = [f'REM ここで設定の{x}を確かめてから進みます\n' for x in 'あいうえお']; head = 'b.bat\n</parameter>\n<parameter=text>\n'; loop = dict(zip([head] + turns, turns + [turns[0]])); loop |= {'</think>': says, says: '<|im_end|>', '\n': head}
    with Server(program, pack('loop', json.dumps(loop)), os.path.join(d, 'h')) as s:  # the text of its call has no end
        a = send(s, text='設定ファイルを作って。', new=True, max_tokens=20000); m = s.get('/api/chats/' + a.id)['messages'][-1]; l = [x['result'] for x in m['steps'] if 'over and over' in x.get('result', '')]; check(len(l) >= 1 and a.done['tokens'] < 12000 and not s.get(f'/api/chats/{a.id}/work')['files'], 'a call that writes the same lines without end is broken off, and it is told so', [len(l), a.done, [x.get('result', '')[:80] for x in m['steps']]])
    was = [f'{i}番目の行を写しています。\n' for i in range(60)]; rest = '</parameter>\n</function>\n'
    edit = '\n<function=edit_file>\n<parameter=path>\na.txt\n</parameter>\n<parameter=old>\n'; copy = dict(zip([edit] + was, was + [rest])); copy |= {'</think>': '<tool_call>', '<tool_call>': edit, rest: '</tool_call>', '</tool_call>': '<|im_end|>'}
    with Server(program, pack('copy', json.dumps(copy)), os.path.join(d, 'k')) as s:  # it copies a whole file to change a line of it
        a = send(s, text='設定ファイルを作って。', new=True, max_tokens=20000); m = s.get('/api/chats/' + a.id)['messages'][-1]; l = [x['result'] for x in m['steps'] if 'was broken off' in x.get('result', '')]; check(1 <= len(l) <= 2 and 'copying them takes minutes' in l[0], 'a change that copies half of a file is broken off', [len(l), a.done, [x.get('result', '')[:80] for x in m['steps']]])
    long = [f'- {i}番目の設定ファイルの書き方を、ここまでに一つずつ確かめました。\n' for i in range(12)]; report = dict(zip(['</think>'] + long, long + ['<|im_end|>'])); again = pack('again', json.dumps(report))
    with Server(program, again, os.path.join(d, 'g')) as s:  # told to go on, it gives the same report once more
        a = send(s, text='設定ファイルを作って。', new=True, max_tokens=1500); check(not runs(a, 'cut') or 'a1' in a.text, 'the first report stands', a.events); n = len(runs(a, 'cut'))
        b = send(s, a.id, '進めろ', max_tokens=1500); cut = [x['text'] for x in runs(b, 'cut')]; check(any(x.count('番目の設定ファイル') >= 4 and x.count('番目の設定ファイル') < 12 for x in cut), 'the last answer is not given once more: it is told so while it writes, once', [n, cut])
        s.end(); s.env['MK_FAR'] = '0'; s.start(); a = send(s, text='設定ファイルを作って。', new=True, max_tokens=1500); b = send(s, a.id, '進めろ', max_tokens=1500); quiet(s); l = runs(b, 'cut')
        n = send(s, a.id, 'ありがとう。', max_tokens=8).done; check(l and n['read_tokens'] < n['total'] / 2, 'after an answer of which a part was cut away, only what comes behind it is read again', [len(l), n])
    fix = '次に b.yml のファイルを作成します。\n'; one = 'a.yml\n</parameter>\n<parameter=text>\nx = 1\n</parameter>\n</function>\n'; two = 'write_file>\n<parameter=path>\nb.yml\n</parameter>\n<parameter=text>\ny = 2\n</parameter>\n</function>\n'
    with Server(program, pack('goes', json.dumps({'</think>': fix, fix: fix, '\n': one, one: '</tool_call>', '</tool_call>': '<|im_end|>', '=': two, two: '</tool_call>'})), os.path.join(d, 'v')) as s:  # with one file of two there, it says over and over what comes next
        a = send(s, text='設定ファイル a.yml と b.yml を作って。', new=True, max_tokens=1500); m = s.get('/api/chats/' + a.id)['messages'][-1]; check([f['path'] for f in s.get(f'/api/chats/{a.id}/work')['files']] == ['a.yml', 'b.yml'], 'a call is begun for it, and the second file is made', m)
        check(a.done['repeats'] and m['text'].strip() == fix.strip(), 'one that goes on so ends without an error', [a.events[-1], m['text']])
    asks = 'ファイルを作成しますか？'; first = pack('asks', json.dumps({'</think>': asks, asks: '<|im_end|>', '\n': body, body: '</tool_call>', '</tool_call>': '<|im_end|>'}))
    with Server(program, first, os.path.join(d, 'q')) as s:  # it would end with a question
        a = send(s, text='設定ファイルを作って。', new=True, max_tokens=300); check([(f['path'], f['size']) for f in s.get(f'/api/chats/{a.id}/work')['files']] == [('a.txt', 6)] and [x['text'] for x in runs(a, 'cut')] == [asks], 'who asks for files is not asked whether they are to be made', a.events)
        a = send(s, text='設定ファイルとは？', new=True, max_tokens=300); check(not s.get(f'/api/chats/{a.id}/work')['files'] and asks in a.text, 'who does not is', a.events)
    which = 'どの方式で進めるか教えてください。'; option = pack('which', json.dumps({'</think>': which, which: '<|im_end|>', '\n': body, body: '</tool_call>', '</tool_call>': '<|im_end|>'}))
    with Server(program, option, os.path.join(d, 'w')) as s:  # it asks which way to take, and is told to go on
        a = send(s, text='設定ファイルを作って。', new=True, max_tokens=300); b = send(s, a.id, '進めろ', max_tokens=300); check(not runs(a, 'cut') and [x['text'] for x in runs(b, 'cut')] == [which] and not runs(b, 'error'), 'told to go on, it does not ask which way once more', [a.events, b.events])
    look = '\n<function=run_command>\n<parameter=command>\nls\n</parameter>\n</function>\n'; first = pack('first', json.dumps({'</think>': ['<tool_call>', says], '<tool_call>': look, look: '</tool_call>', says: '<|im_end|>', '\n': body, body: '</tool_call>', '</tool_call>': '<|im_end|>'}))
    with Server(program, first, os.path.join(d, 'l')) as s:  # it looks around first
        a = send(s, text='設定ファイルを作って。', new=True, max_tokens=2000); l = [x['tool'] for x in runs(a, 'run')]; check(l.count('write_file') == 1 and l[-1] == 'write_file' and s.get(f'/api/chats/{a.id}/work')['files'][0]['path'] == 'a.txt' and 'ファイルは1つも' not in a.text, 'who only looks around for files that are to be made begins with them in the end', a.events)
        a = send(s, text='このフォルダのPythonのコードを試して。', new=True, max_tokens=2000); check('write_file' not in [x['tool'] for x in runs(a, 'run')], 'not if none are to be made', a.events)
    mute = pack('mute', json.dumps({'\n': '一つ目', '一つ目': '\n</parameter>', '<think>': '</think>', '</think>': '<|im_end|>'}))
    with Server(program, mute, os.path.join(d, 'm')) as s:  # an agent from which nothing comes
        go = {'agent': True, 'temperature': 0}; a = send(s, text='xを出して。', new=True, **go); a = Answer(list(s.listen('/api/send', {'chat': a.id, 'more': True, 'options': go}))); m = s.get('/api/chats/' + a.id)['messages'][-1]; check(a.done['agent'] == 'done' and m['agent']['rounds'] < 12 and m['agent']['plan'][0]['state'] == 'failed', 'it is not asked the same to the last round', [a.done, m])
    torn = '<web_search>\nabout>\n猫\n'; tears = pack('torn', json.dumps({'\n': '調べる', '調べる': '\n</parameter>', '<think>': '</think>', '</think>': torn, torn: '<|im_end|>'}))
    with Server(program, tears, os.path.join(d, 'u')) as s:  # so in a plain answer
        a = send(s, text=ORDER, new=True, max_tokens=600); check([x['text'] for x in runs(a, 'cut')] == [torn] * 2, 'a call in a form of its own is taken back and asked for again, twice at most', a.events)
        a = send(s, text='<plan> とは？', new=True, max_tokens=300); check(not runs(a, 'cut'), 'not where nothing can be called', a.events)
    with Server(program, tears, os.path.join(d, 'r')) as s:  # an agent that writes its calls in a form of its own
        a = send(s, text='猫を調べて。', new=True, **go); a = Answer(list(s.listen('/api/send', {'chat': a.id, 'more': True, 'options': go}))); m = s.get('/api/chats/' + a.id)['messages'][-1]; p = m['agent']['plan']
        check(runs(a, 'cut') and all(x['text'].startswith('<web_search>') for x in runs(a, 'cut')) and '<web_search>' not in json.dumps(m['agent']) and p[0]['state'] == 'failed', 'what is no call is taken back, and never passes for what a step has found', [runs(a, 'cut'), m])
    class Found(notes.Door): pass
    web, how, env = notes.service(os.path.join(d, 'web'), Found); heard = notes.Door.heard; seeks = notes.call('web_search', 'Linuxの予定表', 'linux calendar') + '\n</function>\n'; body = 'a.yml作成\n</parameter>\n<parameter=text>\nx = 1\n</parameter>\n</function>\n'
    circle = pack('circle', json.dumps({'<think>': '</think>', '</think>': '<tool_call>', '<tool_call>': seeks, seeks: '</tool_call>', '\n': body, body: '</tool_call>', '</tool_call>': '<|im_end|>'}))
    with Server(program, circle, os.path.join(d, 's'), *how, env=env) as s:  # an agent that only wants to search, the same again and again
        a = send(s, text='設定ファイルを作って。', new=True, search=True, **go); a = Answer(list(s.listen('/api/send', {'chat': a.id, 'more': True, 'options': {**go, 'search': True}}))); m = s.get('/api/chats/' + a.id)['messages'][-1]
        check(len(runs(a, 'search')) == 1 == len(heard) and 'linux calendar' in heard[0] and '1400万' not in m['text'], 'its search goes out, though the order has none of its words, and once only', [runs(a, 'search'), heard])
        check([f['path'] for f in s.get(f'/api/chats/{a.id}/work')['files']] == ['a.yml作成'] and a.done['agent'] == 'done' and m['agent']['rounds'] < 10, 'then the file is begun for it', [a.done, m])
    with Server(program, circle, os.path.join(d, 'sp'), *how, env=env) as s:  # the same as a plain answer
        a = send(s, text='設定ファイル a.yml と b.yml を作って。', new=True, search=True, max_tokens=3000); m = s.get('/api/chats/' + a.id)['messages'][-1]; l = [x['result'] for x in m['steps'] if 'まだ無いもの: a.yml、b.yml' in x.get('result', '')]
        check(len([x for x in runs(a, 'run') if x['tool'] == 'write_file']) >= 2 and l and a.done['tokens'] < 2000, 'searches in vain do not end the work with files, and it is told which are not there', [a.done, m])
    ask = 'ssh の手順を書いて。設定ファイル a.md を作って。'; bad = 'a.md\n</parameter>\n<parameter=text>\nssh -N -R 25565:localhost:25565 a@vps\n</parameter>\n</function>\n'
    seeks_on = pack('seeks', json.dumps({'<think>': '</think>', '</think>': '<tool_call>', '<tool_call>': seeks, seeks: '</tool_call>', '\n': bad, bad: '</tool_call>', '</tool_call>': '<|im_end|>'}))
    with Server(program, seeks_on, os.path.join(d, 'sq'), *how, env=env) as s:  # it searches on and on, and the file has a fault
        a = send(s, text=ask, new=True, search=True, max_tokens=3000); m = s.get('/api/chats/' + a.id)['messages'][-1]; l = [x['result'] for x in m['steps'] if 'can be mended without one' in x.get('result', '')]
        check(l and 'a.md' in l[0] and len(l) < 5 and a.done['tokens'] < 2500, 'and when a file has a fault, it is told so instead of being sent to its answer', [a.done, m])
    short = pack('short', calls('write_file', path='a.md', text='Minecraft: java -jar server.jar')); ends = pack('ends', calls('step_done', result='済んだ'))
    with Server(program, short, os.path.join(d, 'e')) as s:  # instructions for a server that leave out what it cannot start without
        id = send(s, text='マイクラのサーバーの設定ファイルを作って。', new=True, max_tokens=3000).id; quiet(s); there = [f['path'] for f in s.get(f'/api/chats/{id}/work')['files']]; s.end(); s.how[2] = ends; s.start(); a = send(s, id, 'マイクラのサーバーの手順を作って。', **go); a = Answer(list(s.listen('/api/send', {'chat': id, 'more': True, 'options': go}))) if a.done.get('agent') == 'ask' else a; p = s.get('/api/chats/' + id)['messages'][-1]['agent']['plan']
        l = [x['text'] for x in p if '確認で見つかった点' in x['text']]; check(a.done['agent'] == 'done' and len(l) == 2 and all('eula.txt' in x for x in l), 'what the program can see for itself is looked for again after the mending', [there, a.done, p])
    apart = pack('apart', calls('run_code', language='python', input='-', code="import os; print('apart' if os.environ.get('APART') else 'free')")); vault = os.path.join(d, 'vault'); os.makedirs(os.path.join(vault, '.obsidian')); open(os.path.join(vault, '鯨.md'), 'w', encoding='utf-8').write('# 鯨\n鯨の好物はイカ。\n')
    with Server(program, apart, os.path.join(d, 'n')) as s:
        notes.own(s); s.ask('POST', '/api/notes', {'path': vault, 'folder': ''}); go = {'notes': True, 'max_tokens': 2000}; a = send(s, text='鯨の好物は？', new=True, **go); check(s.get('/api/chats/' + a.id).get('notes') == 'read', 'the notes were read', a.events)
        a = send(s, a.id, ORDER, **go); check(printed(a) == {'apart\n'}, 'what runs after that reaches no network', a.events); a = send(s, text=ORDER, new=True, **go); check(printed(a) == {'free\n'}, 'in another conversation it may', a.events)
    waits = pack('waits', calls('run_code', language='python', input='-', code='import time; print("a", flush=True); time.sleep(60)'))
    with Server(program, waits, os.path.join(d, 'd')) as s:
        t = time.time(); l = []
        for x in s.events('', ORDER, new=True): l.append(x); x['type'] == 'ran' and s.stop()
        check(l[-1]['type'] == 'done' and l[-1]['stopped'] and time.time() - t < 20, 'it can be stopped while something runs', l[-1])
    fails = pack('fails', calls('run_code', 'テストはすべて通りました。', language='python', input='-', code='print(x)'))
    with Server(program, fails, os.path.join(d, 'e')) as s:
        a = send(s, text=ORDER, new=True, max_tokens=2000); check('NameError' in s.get('/api/chats/' + a.id)['messages'][-1]['steps'][0]['result'] and '最後の実行は' in a.text, 'an error is read, and a claim against it put right', a.text)
        # The agent, with a model that goes round in circles
        go = {'agent': True, 'temperature': 0}; a = send(s, text='xを出して。', new=True, **go); m = s.get('/api/chats/' + a.id)['messages'][-1]
        check(s.get('/api/chats')[0].get('agent') == 'ask' and a.done['agent'] == 'ask' and a.done['more'] and [x['text'] for x in m['agent']['plan']] == ['一つ目', '二つ目'] and not runs(a, 'run'), 'its plan is shown first', a.events)
        s.ask('POST', '/api/agent', {'chat': a.id, 'do': 'steer', 'text': 'yも出して'}); s.end(); s.start(); on = lambda: Answer(list(s.listen('/api/send', {'chat': a.id, 'more': True, 'options': go}))); b = on(); m = s.get('/api/chats/' + a.id)['messages'][-1]
        check([len(x.get('log', [])) >= 0 and 'sources' in x for x in runs(b, 'plan')][:2] == [True, False] and 'agent' not in s.get('/api/status'), 'the first plan tells what was done before', runs(b, 'plan')[:2])
        check(b.done['agent'] == 'done' and m['agent']['state'] == 'done' and not m.get('more') and len(runs(b)) == 8 and [x['state'] for x in m['agent']['plan']][:2] == ['failed', 'failed'], 'after a new start it goes on, what goes round in circles leaves the step, and the second time the work', (b.done, m)); check([x['text'] for x in runs(b, 'steered')] == [] and '最後の実行は' in m['text'], 'the report is held against the record', m['text'])
        c = send(s, a.id, 'ありがとう', max_tokens=5); check(c.done['type'] == 'done', 'and the conversation goes on', c.done); quiet(s); check(not odd(tree(os.path.join(d, 'e')), CHATS), 'nothing else is left', tree(os.path.join(d, 'e')))
        a = send(s, text='もう一つ。', new=True, **go); l = []
        for x in s.listen('/api/send', {'chat': a.id, 'more': True, 'options': go}):
            l.append(x)
            if x['type'] == 'run': at = s.get('/api/status').get('agent'); check(at is None or at['chat'] == a.id and at['steps'] == 2, 'the status tells its step', at)
            if x['type'] == 'run' and len([y for y in l if y['type'] == 'run']) == 1: s.ask('POST', '/api/agent', {'chat': a.id, 'do': 'steer', 'text': '赤で'}); s.ask('POST', '/api/agent', {'chat': a.id, 'do': 'pause'})
        check(l[-1].get('agent') == 'paused' and [x['text'] for x in l if x['type'] == 'steered'] == ['赤で'], 'it is told something, and pauses', l[-3:]); b = Answer(list(s.listen('/api/send', {'chat': a.id, 'more': True, 'options': go}))); check(b.done.get('agent') == 'done', 'and goes on', b.done)
sys.exit(check.bad != 0)
