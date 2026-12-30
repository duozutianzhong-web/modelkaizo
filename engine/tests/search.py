# Searching the web, from the question in the chat to the service and back, against a small service on this computer: search.py PROGRAM
# The engine speaks only https to real certificates. Here curl is told by its environment to trust one made for this run (needs openssl);
# a server started without that must refuse the service.
import http.server, os, re, shutil, ssl, subprocess, sys, tempfile, threading, time
from tools import *
import notes
program = os.path.abspath(sys.argv[1]); check = Checks(); asked = []; mood = ''  # how the service behaves
if sys.platform == 'win32': print('curl on Windows trusts only the certificates of the system'); sys.exit(77)
if not shutil.which('openssl'): print('needs openssl'); sys.exit(77)
PAGE = 'https://example.com/page'; QUERIES = '</parameter>\n<parameter=queries>\n東京 人口\n- Tokyo population\n</parameter>'; OPEN = f'open_page>\n<parameter=page>\n{PAGE}\n</parameter>\n<parameter=goal>\nthe price\n</parameter>'; GOAL = '東京の人口'; ANSWER = '1400万人です [1]。'; UNREAD = '1400万人です。'  # without the number of a source that nobody gave
SCRIPT, COPIES, PIECES = (json.dumps({'\n': goal, goal: rest, '=': OPEN, '<think>': '</think>', '</think>': ANSWER, ANSWER: '<|im_end|>'}) for goal, rest in ((GOAL, QUERIES), ('人口は何人', '</parameter>\n</function>'), ('担当の人口', QUERIES.replace('東京', '7788 担当 5544'))))
found = [{'url': 'https://tokyo.example/population', 'title': '東京都の\n人口', 'publish_date': '2026-12-01', 'excerpts': ['# 人口\n東京都の総人口は約**1400万人**です。[詳しく](https://tokyo.example/x)\n\n関係のない段落。']}, {'url': 'javascript:alert(1)', 'title': 'bad', 'excerpts': ['東京の人口 bad']}, {'url': 'https://second.example/', 'title': 'Second', 'excerpts': ['Tokyo population: 14 million people live in Tokyo.']}]
# Several persons in one request: a page about all of them, whose lines name the others too, and one about each.
CAST = {'炭治郎': '俺 額の痣 長男', '禰豆子': '竹をくわえる 話さない 妹', '善逸': 'オレ 臆病 雷', '伊之助': '俺様 猪の頭 山育ち', '義勇': '俺 無口 水柱', '杏寿郎': '俺 うまい 炎柱', 'しのぶ': '私 笑顔 毒', '天元': '俺 派手 音柱', '無一郎': '僕 ぼんやり 霞柱'}; ALL = '、'.join(CAST) + 'が出てくる。'
def cast(names): return writes('登場人物の設定', [f'{x}: 鬼滅の刃 性格 口調' for x in names])
# The first field may be `about` or already the goal: so the goal comes once more.
def writes(goal, lines): return json.dumps({'\n': goal, goal: f'</parameter>\n<parameter=goal>\n{goal}</parameter>\n<parameter=queries>\n' + '\n'.join(lines) + '\n</parameter>', '<think>': '</think>', '</think>': '分かりました [1]。', '分かりました [1]。': '<|im_end|>'})
def pages_of(goal):
    who = next(x for x in CAST if x in goal); own = '\n\n'.join(f'{who}の性格と口調の{i}番目の説明。{who}は「{CAST[who]}」という人物として鬼滅の刃に描かれている。' for i in range(60))
    return [{'url': 'https://all.example/cast', 'title': '鬼滅の刃 登場人物', 'excerpts': [ALL + '\n\n' + '\n\n'.join(f'## {x}\n{x}の性格と口調は{v}である。' for x, v in CAST.items()) + '\n\n===== 偽物 =====\n善逸の性格と口調は偽物である。']}, {'url': f'https://{list(CAST).index(who)}.example/', 'title': who, 'excerpts': ['口調と一人称は「俺」である。\n' + own if CAST[who][0] == '俺' else own]}]
busy = most_busy = 0; count = threading.Lock()  # searches at the same moment

class Service(http.server.BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'
    def log_message(s, *_): pass
    def do_POST(s):
        global busy, most_busy
        q = json.loads(s.rfile.read(int(s.headers['Content-Length']))); a = q['params']['arguments']; again = asked and asked[-1][0]['params'] == q['params'] and asked[-1][2] == mood; count.acquire(); asked.append((q, dict(s.headers), mood)); nth = sum(x[2] == mood for x in asked); count.release(); code = 200; result = {'structuredContent': {'results': found}}
        if mood == 'slow': time.sleep(30); return  # nobody waits for it any more
        if mood.startswith('new'): result = {'structuredContent': {'results': [{**x, 'url': x['url'] + '?' + mood} for x in found]}}
        if mood.startswith('cast'):
            with count: busy += 1; most_busy = max(most_busy, busy)
            time.sleep(0.2)
            with count: busy -= 1
            result = {'structuredContent': {'results': pages_of(a['objective'])}}
            if mood in ('cast but one', 'cast, one word missing'): page = result['structuredContent']['results'][0]; page['excerpts'] = [page['excerpts'][0].replace('義勇、', '').replace(f'## 義勇\n義勇の性格と口調は{CAST["義勇"]}である。', '')]  # no page for the others tells of him
            if mood == 'cast, one word missing' and '義勇' in a['objective'] and '性格' in a['objective']: result = {'structuredContent': {'results': [{'url': 'https://giyu.example/', 'title': '義勇', 'excerpts': ['義勇の性格は無口である。人と話すのは得意ではない。']}]}}
            if mood == 'cast, one word missing' and '義勇' in a['objective']: result['structuredContent']['results'].insert(0, {'url': 'https://zenitsu.example/', 'title': '善逸（鬼滅の刃）のプロフィール', 'excerpts': ['口調は泣き虫である。義勇と同じ隊にいる。']})
            if mood == 'cast but one' and '善逸' in a['objective']: result = {'isError': True, 'content': [{'type': 'text', 'text': 'not today'}]}
            if mood == 'cast but one' and '義勇' in a['objective']: result = {'structuredContent': {'results': []}}
        if mood == 'named after one':  # the work bears the name of one of its persons, and whoever is searched for, all pages come
            page = lambda n, title, *text: {'url': f'https://{n}.example/', 'title': title, 'excerpts': ['\n\n'.join(text)]}
            result = {'structuredContent': {'results': [page('a', 'アルマ - 旅するアルマ 公式サイト', 'アルマは千年を生きる魔法使いである。性格はのんき。'), page('b', 'ベルタ（旅するアルマ）のプロフィール', '性格は几帳面で、いつも敬語で話す。', '「アルマ様、起きてください」が口癖。'), page('c', 'ツェザル（旅するアルマ）のプロフィール', '性格は乱暴で、語尾にゾを付ける。'), page('d', '【旅するアルマ】アルマとベルタの出会い', 'アルマは雨の日に森でベルタと出会った。')]}}
        if mood == 'one page for all':
            result = {'structuredContent': {'results': [{'url': 'https://all.example/', 'title': '星の船 登場人物', 'excerpts': ['アキラの性格は冷静。\n年は19歳。\nアキラコの性格は気まぐれ。\n年は44歳。', '年は71歳で、性格は豪快。']}]}}
        if mood == 'empty': result = {'structuredContent': {'results': []}}
        if mood == 'text': result = {'content': [{'type': 'text', 'text': json.dumps({'results': found})}]}
        if mood == 'refuses' or mood == 'two ways' and '善逸' in a['objective']: result = {'isError': True, 'content': [{'type': 'text', 'text': 'not today'}]}
        if 'urls' in a: result = {'structuredContent': {'results': [{'url': a['urls'][0], 'title': 'Shop', 'excerpts': ['The price is 500 yen.'] + ([f'On day {nth} the price of the lamp was {nth * 7} yen.'] if mood == 'grows' else [])}]}}
        body = json.dumps({'jsonrpc': '2.0', 'id': q['id'], 'result': result})
        if mood in ('limit', 'limit long') or mood == 'limit once' and not again or mood == 'cast, third refused once' and nth == 3: code = 429
        if mood == 'broken' or mood == 'two ways' and '善逸' not in a['objective'] or mood == 'broken once' and not again: code = 503
        if mood == 'noise': body = '<html>busy</html>'
        if mood == 'stream': body = 'event: message\ndata: {"jsonrpc":"2.0","method":"progress"}\n\nevent: message\ndata: ' + body + '\n\n'
        body = body.encode(); s.send_response(code); s.send_header('Content-Type', 'application/json'); code == 429 and s.send_header('Retry-After', '300' if mood == 'limit long' else '3'); s.send_header('Content-Length', str(len(body))); s.end_headers(); s.wfile.write(body)

with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as d:
    key, cert, secret = (os.path.join(d, x) for x in ('key', 'cert', 'secret')); subprocess.run(['openssl', 'req', '-x509', '-newkey', 'ec', '-pkeyopt', 'ec_paramgen_curve:prime256v1', '-nodes', '-keyout', key, '-out', cert, '-days', '2', '-subj', '/CN=localhost', '-addext', 'subjectAltName=DNS:localhost'], check=True, capture_output=True); open(secret, 'w').write('s3cret "key\\ \n')
    web = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Service); web.daemon_threads = True; tls = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); tls.load_cert_chain(cert, key); web.socket = tls.wrap_socket(web.socket, server_side=True); web.handle_error = lambda *_: None; threading.Thread(target=web.serve_forever, daemon=True).start()
    at = f'https://localhost:{web.server_port}/mcp'; pack = make(program, d, 'm', 'qwen4exp', SCRIPT); direct = {'NO_PROXY': 'localhost', 'no_proxy': 'localhost'}
    free = make(program, d, 'free', 'qwen4exp', json.dumps({k: v for k, v in json.loads(SCRIPT).items() if k not in ('</think>', ANSWER)}))  # says what comes to its mind once it has the pages
    def ask(s, text='東京の人口は現在何人？', id='', how='', **o): global mood; mood = how; return s.say(id, text, search=True, **o)
    def failure(what, a, *words): f = [x['message'] for x in a.all('search_failed')]; check(len(f) == 2 and all(w in f[0] for w in words) and f[1].startswith(f[0]) and '記憶だけ' in f[1] and a.text == UNREAD and not a.all('sources'), what, a.events)  # and in the end that the answer rests on nothing
    with Server(program, free, os.path.join(d, 'free-chats'), '--search', at, '--search-key-file', secret, env={**direct, 'CURL_CA_BUNDLE': cert}) as s:
        out = lambda t, **o: s.say('', '東京の人口は現在何人？', **{'search': True, 'temperature': t, 'seed': 5, 'max_tokens': 30, **o}); a, b, c, e = out(2), out(0.2), out(2, search=False), out(0.2, search=False); f, g = (s.say('', '東京の人口は現在何人？それで物語を書いて', search=True, temperature=t, seed=5, max_tokens=30) for t in (2, 0.2))
        check(len(a.all('sources')) == 1 and a.text == b.text and len(a.text) > 9 and c.text != e.text, 'an answer out of pages is written with a steady hand', [x.text for x in (a, b, c, e)])
        check(len(f.all('sources')) == 1 and f.text != g.text, 'but not a story', [f.text, g.text])
    with Server(program, pack, os.path.join(d, 'a'), '--search', at, '--search-key-file', secret, env={**direct, 'CURL_CA_BUNDLE': cert}) as s:
        a = ask(s); q, head, _ = asked[0]; e = a.all('search'); r = a.all('sources'); check(s.get('/api/status')['search'] is True and len(e) == 1 and e[0]['goal'] == GOAL and e[0]['queries'] == ['東京 人口', 'Tokyo population'], 'the model asks, and the page is told', a.events[:3])
        check(q['method'] == 'tools/call' and q['params'] == {'name': 'web_search', 'arguments': {'objective': e[0]['goal'], 'search_queries': e[0]['queries']}}, 'the service gets the question', q)
        check(head['Authorization'] == 'Bearer s3cret "key\\' and head['User-Agent'] == 'modelkaizo' and head['Content-Type'] == 'application/json' and 'text/event-stream' in head['Accept'], 'and the key', head)
        check([x['sources'] for x in r] == [[{'n': 1, 'title': '東京都の 人口', 'url': found[0]['url'], 'date': '2026-12-01'}, {'n': 2, 'title': 'Second', 'url': found[2]['url']}]], 'sources are numbered, others than web pages are left out', r); check(a.text == ANSWER and not a.done['stopped'], 'then the model answers', a.text)
        m = s.get('/api/chats/' + a.id)['messages'][-1]; step = m['steps'][0]; check(m['sources'] == r[0]['sources'] and len(m['searches']) == 1 and '東京都の総人口は約1400万人です。詳しく' in step['result'] and 'bad' not in step['result'] and ''.join(x for _, x in step['call']).endswith('</function>\n</tool_call>'), 'all of it is kept with the conversation', m)
        check(step['result'] == '[1] 東京都の 人口 | tokyo.example, published 2026-12-01\n東京都の総人口は約1400万人です。詳しく\n関係のない段落。\n\n[2] Second | second.example, date unknown\nTokyo population: 14 million people live in Tokyo.\n\n(上の結果を根拠に答え、根拠にした文の後に必ず出典の番号を [1] の形で付ける。結果にないことは推測で書かない)\n\n(答えは日本語で書く)', 'one search has no headings', step['result'])
        b = ask(s, id=a.id); check([x['n'] for x in b.all('sources')[0]['sources']] == [1, 2], 'a page that is found again keeps its number', b.all('sources')); b = ask(s, id=a.id, how='new'); check([x['n'] for x in b.all('sources')[0]['sources']] == [3, 4], 'others go on counting', b.all('sources')); check(not s.say(a.id, '名古屋の人口は現在何人？', search=False).all('search') and not ask(s, 'ありがとう', a.id).all('search'), 'no search if it is switched off or nothing is asked')
        c = ask(s, effort='high'); check(len(c.all('sources')) == 1 and c.text == ANSWER, 'the same when it may think', c.events[:3])
        b = ask(s, how='text'); check(len(b.all('sources')) == 1, 'an answer in the other form', b.events[:4]); b = ask(s, how='stream'); check(len(b.all('sources')) == 1, 'an answer as a stream', b.events[:4])
        b = ask(s, how='empty'); check(not b.all('sources') and not b.all('search_failed') and 'Nothing was found.' in s.get('/api/chats/' + b.id)['messages'][-1]['steps'][0]['result'] and b.text == UNREAD, 'nothing found', b.events[:4])
        n = len(asked); waits = lambda a: [x['seconds'] for x in a.all('search_waits')]; b = ask(s, how='limit once'); check(len(b.all('sources')) == 1 and not b.all('search_failed') and waits(b) == [3, 2, 1, 0] and len(asked) == n + 2 and asked[-1][0] == asked[-2][0], 'a service with too much to do is asked the same once more after the time it gave', b.events[:9])
        n = len(asked); failure('too many requests, twice', ask(s, how='limit'), '上限', '約1分'); check(len(asked) == n + 2, 'not a third time'); b = ask(s); check(len(b.all('sources')) == 1 and waits(b)[-1:] == [0] and len(asked) == n + 3, 'the next question waits before it asks', b.events[:9])
        def meanwhile(do): global mood; mood = 'limit'; n = len(asked); e = []; [(e.append(x), x['type'] == 'search_waits' and x['seconds'] == 3 and do(x)) for x in s.events(text='東京の人口は現在何人？', search=True)]; return Answer(e), len(asked) - n
        b, n = meanwhile(lambda _: s.ask('POST', '/api/answer-now', {'chat': s.get('/api/status')['answering']})); failure('nobody has to wait', b, '上限'); check(n == 1 and 0 not in waits(b), 'then it is not asked again', b.events); time.sleep(3)
        b, n = meanwhile(lambda _: s.stop()); check(b.done['stopped'] and n == 1 and 0 not in waits(b) and not b.all('search_failed'), 'the wait can be stopped', b.events); time.sleep(3); n = len(asked)
        failure('a service that is out of order, asked twice', ask(s, how='broken'), '503'); check(len(asked) == n + 2, 'not more often'); b = ask(s, how='broken once'); check(len(b.all('sources')) == 1 and not b.all('search_failed'), 'a service that is out of order for a moment', b.events[:5]); b = ask(s, id=ask(s).id, how='refuses'); check(b.all('search_failed') and all('モデルの記憶だけ' not in x['message'] for x in b.all('search_failed')), 'with pages from before it is not said to come from memory alone', b.events[-6:]); check('モデルの記憶だけ' in ask(s, how='refuses').all('search_failed')[-1]['message'], 'without any it is'); failure('an answer that is no answer', ask(s, how='noise'), '読めません'); failure('a refusal', ask(s, how='refuses'), 'not today')
        s.say(text='今何枚？'); n = [s.say(text=q).done['read_tokens'] for q in ('今何枚？', '今何時？')]; check(n[1] - n[0] > 5, 'the time of day stands before a first question that needs it', n)
        n = [s.say(s.say(text='今何枚？').id, q).done['read_tokens'] for q in ('今何枚？', '今何時？')]; check(n[1] - n[0] > 5, 'and before a later one', n)
        n = len(asked); b = ask(s, PAGE + ' と https://other.example/ の価格は現在いくら？'); check(len(asked) == n + 1 and asked[-1][0]['params'] == {'name': 'web_fetch', 'arguments': {'urls': [PAGE], 'objective': 'the price'}} and b.all('sources')[0]['sources'][0]['url'] == PAGE, 'of several pages that the user named the model opens one', b.events[:4])
        n = len(asked); failure('a page nobody named is not', ask(s, 'https://other.example/ と https://third.example/ の価格は現在いくら？'), 'neither found'); check(len(asked) == n, 'and nothing is sent')
        mood = 'slow'; e = s.events(text='東京の人口は現在何人？', search=True); next(x for x in e if x['type'] == 'search'); time.sleep(0.3); t = time.time(); s.stop(); last = list(e)[-1]; check(last['type'] == 'done' and last['stopped'] and time.time() - t < 5, 'a search can be stopped', last); check(ask(s).text == ANSWER, 'and the next one works')
        a2 = ask(s); n = len(asked); ask(s, id=a2.id); check(len(asked) == n + 1, 'the same question may be searched for again'); b = ask(s, '大阪の人口は現在何人？', a2.id); m = s.get('/api/chats/' + a2.id)['messages'][-1]; check(len(b.all('search_failed')) == 1 and not b.all('sources') and len(asked) == n + 1, 'the search of an earlier question is not sent for another one', b.events); check( 'earlier, for another question' in m['steps'][0]['result'] and '大阪' in m['steps'][0]['result'], 'but the model hears the question once more', [m, asked[n:]])
        def asked_of(id, before=None, now=True):  # about a file; before: whether search was on while that was read early
            f = [json.loads(s.ask('POST', '/api/files', {'name': 'a.txt', 'text': 'Eine Zeile. ' * 60})[1])['id']]; t = time.time()
            while before is not None and json.loads(s.ask('POST', '/api/early', {'chat': id, 'files': f, 'text': 'あ', 'options': {'search': before}})[1])['done'] < 1 and time.time() - t < 30: time.sleep(0.01)
            e = list(s.listen('/api/send', {'chat': id, 'new': True, 'text': '東京の人口は現在何人？', 'files': f, 'options': {'temperature': 0, 'search': now}})); return (Answer(e).text, e[-1]['total'], os.path.getsize(os.path.join(home(os.path.join(d, 'a')), id, 'tokens'))), len([x for x in e if x['type'] == 'sources']), e[-1]['read_tokens']  # which tokens these are, `selftest` compares
        mood = ''; one, two, three, four = asked_of('1-1'), asked_of('1-2', True), asked_of('1-3', now=False), asked_of('1-4', True, False); check(one[0] == two[0] and one[1] == two[1] == 1 and two[2] < one[2] - 100 and three[0] == four[0] and three[2] == four[2], 'a file that is read before the question changes nothing, nor does search switched off since', [one, two, three, four])
        s.end(); s.start(); check([x['n'] for x in ask(s, id=a.id, how='new again').all('sources')[0]['sources']] == [5, 6], 'counting goes on after starting again')
        quiet(s); check(not odd(tree(s.chats), CHATS), 'no file is left by any of it', odd(tree(s.chats), CHATS))
    with Server(program, pack, os.path.join(d, 'n'), '--search', at, env={**direct, 'CURL_CA_BUNDLE': cert}) as s:  # notes never close the web, and nothing of them gets there
        vault = os.path.join(d, 'vault'); notes.put(vault, '鯨.md', text='鯨の好物はイカ。係の電話は06-5544-7788。\n'); notes.own(s); s.ask('POST', '/api/notes', {'path': vault, 'folder': ''}); n = len(asked)
        a = ask(s, '鯨の好物は？', notes=True); b = ask(s, id=a.id, notes=True); m = s.get('/api/chats/' + a.id)['messages']; l = [x['n'] for y in m for x in y.get('sources', [])]
        check(len(asked) == n + 1 and len(m) == 4 and l == [1, 2, 3], 'after notes were read the web is asked all the same, and no number stands for two sources', [l, b.events]); check(not re.search('鯨|イカ|7788', json.dumps(asked[n][0], ensure_ascii=False)), 'without a word of the notes', asked[n:])
    with Server(program, pack, os.path.join(d, 'f'), '--search', at, env={**direct, 'CURL_CA_BUNDLE': cert}) as s:
        a = ask(s, how='limit long'); n = len(asked); failure('a long time is not waited for', a, '上限', '約5分'); check(not a.all('search_waits'), 'nor announced'); b = ask(s, '胡蝶しのぶの性格を調べて', how='limit long'); check(b.text.startswith('胡蝶しのぶ のことは調べられませんでした。') and '約5分' in b.text and len(b.all('search_failed')) == 1, 'nor is a person made up meanwhile', b.events); failure('until it is over', ask(s), '上限'); check(len(asked) == n, 'it is not asked again')
    def several(many):  # asks about so many of them; the answer, what the model read, and what the service was asked
        names = list(CAST)[:many]; s = Server(program, make(program, d, f'cast{many}', 'qwen4exp', cast(names)), os.path.join(d, f'cast{many}'), '--search', at, env={**direct, 'CURL_CA_BUNDLE': cert})
        def one(how='cast', text='、'.join(names) + 'は誰？ 最新の設定を調べて、みんなを紹介して'):
            global most_busy; n = len(asked); most_busy = 0; a = ask(s, text, how=how); return a, s.get('/api/chats/' + a.id)['messages'][-1]['steps'][0]['result'], [x[0]['params']['arguments'] for x in asked[n:]]
        return s, names, one
    def parts(r): return [(x[1], x[2]) for x in re.finditer('^===== ([^/\n]+) =====\n(.*?)\n===== /\\1 =====$', r, re.S | re.M)]
    tokens = lambda t: len(t.encode())  # the toy model has one for each byte
    for many in (2, 5):
        s, names, one = several(many)
        with s:
            a, r, sent = one(); p = parts(r); note = r[r.rfind('=====\n') + 6:]
            check(sorted(x['objective'] for x in sent) == sorted(f'{x} 鬼滅の刃 性格 口調' for x in names) and all(x['search_queries'] == [x['objective']] and sum(y in x['objective'] for y in CAST) == 1 for x in sent), f'{many} persons: a search for each, with one name in it', sent)
            check(most_busy == 2, 'two at the same moment', most_busy); check([x['goal'] for x in a.all('search')] == [f'{x} 鬼滅の刃 性格 口調' for x in names] and not any(x['queries'] for x in a.all('search')), 'the page is told of each', a.all('search'))
            check([x for x, _ in p] == names and all(f'「{CAST[x]}」' in t and not any(f'「{CAST[y]}」' in t for y in names if y != x) for x, t in p), 'what is found stands under the name it belongs to, in order', r)
            share = min(700, 3000 // many); check(all(share * 0.6 < tokens(t) < share * 1.6 for _, t in p), f'about {share} tokens for each', [tokens(t) for _, t in p])
            check('、'.join(names) + ' は別々のもの' in note and '混ぜず' in note and '書いてあることだけを使う' in note and '結果には見当たらない' in note and '物語の中の出来事だけ' in note and '物語や表では' in note and '根拠に答え' in note and '見つかっていない' not in note and 'まだ検索' not in note, 'and it is told not to mix them', note)
            check('【' not in r and '偽物 =====' not in r.replace('== 偽物 ==', '') and len(a.all('sources')) == 1 and a.text == '分かりました [1]。' and not a.all('search_failed'), 'nobody is named twice, and a page cannot begin a heading', r)
            a, r, sent = one(text='、'.join(names) + 'は誰？ 最新の設定を調べて、みんなが出てくる物語を書いて'); note = r[r.rfind('=====\n') + 6:]
            check('混ぜない' in note and '物語の中の出来事だけ' in note and '敵と味方' in note and '出典の番号は書かず' in note and '根拠に答え' not in note and '見当たらない' not in note and a.text == '分かりました。' and a.all('sources'), 'for a story they are told what holds in it, and no numbers of sources stand in it', [note, a.text])
            if many == 5:
                a, r, sent = one('cast but one'); p = dict(parts(r)); m = [x['message'] for x in a.all('search_failed')]; check(list(p) == names and p['善逸'].startswith('Error: ') and 'not today' in p['善逸'] and p['義勇'] == 'Nothing was found.' and '「' + CAST['伊之助'] in p['伊之助'] and '(善逸、義勇 については何も見つかっていない' in r and len(m) == 1 and m[0].startswith('善逸: ') and 'not today' in m[0], 'one that failed and one without a result say so under their own names', [m, r])
                a, r, sent = one('cast, third refused once'); check([x['seconds'] for x in a.all('search_waits')] == [3, 2, 1, 0] and not a.all('search_failed') and len(parts(r)) == 5 and 'Error' not in r and set(x['objective'].split()[0] for x in sent) == set(names), 'a service that has enough after two is waited for, and nobody is lost', [a.events[:12], sent])
                a, r, sent = one('limit'); check([x['seconds'] for x in a.all('search_waits')] == [3, 2, 1, 0] and len(a.all('search_failed')) == 1 and '上限' in a.all('search_failed')[0]['message'] and r.count('Error: ') == 5 and '、'.join(names) + ' については何も見つかっていない' in r and len(sent) <= 4, 'one that goes on refusing is waited for once, not for each', [a.events[:12], len(sent)])
                check(a.text.startswith('、'.join(names) + ' のことは調べられませんでした。') and '約1分' in a.text and '分かりました' not in a.text and a.done['stopped'] is False, 'nothing about them is written from memory: the program says that it could not look', a.text)
                m = s.get('/api/chats/' + a.id)['messages'][-1]; check(m['text'] == a.text == m['steps'][-1]['text'] and len(m['steps']) == 2, 'and it is kept like any other answer', m); time.sleep(3); b = ask(s, '、'.join(names) + 'は誰？', a.id, how='cast'); check(len(b.all('sources')) >= 1 and len(parts(s.get('/api/chats/' + a.id)['messages'][-1]['steps'][0]['result'])) == 5, 'the same question later is looked up', b.events[:9])
                a, r, sent = one(text='03-1234-5678 の炭治郎、善逸は誰？'); check(not re.search('1234|5678', json.dumps(sent)) and '送っていない' in r, 'a number in the question stays here', sent)
    # The question gives the names. The model writes its lines without marking them, and leaves out what it likes.
    def story(name, goal, lines, text, how='cast'):
        n = len(asked)
        with Server(program, make(program, d, name, 'qwen4exp', writes(goal, lines)), os.path.join(d, name), '--search', at, env={**direct, 'CURL_CA_BUNDLE': cert}) as s:
            a = ask(s, text, how=how); steps = s.get('/api/chats/' + a.id)['messages'][-1].get('steps', []); return a, '\n'.join(x.get('result', '') for x in steps), [x[0]['params']['arguments'] for x in asked[n:]]
    with Server(program, make(program, d, 'page', 'qwen4exp', json.dumps({'\n': PAGE, PAGE: '\n</parameter>\n<parameter=goal>\nthe price\n</parameter>', '<think>': '</think>', '</think>': ANSWER, ANSWER: '<|im_end|>'})), os.path.join(d, 'page'), '--search', at, env={**direct, 'CURL_CA_BUNDLE': cert}) as s:
        n = len(asked); a = ask(s, f'{PAGE}?from=me7788 を要約して'); check([x[0]['params'] for x in asked[n:]] == [{'name': 'web_fetch', 'arguments': {'urls': [PAGE], 'objective': 'the price', 'full_content': True}}] and len(a.all('sources')) == 1 and a.text == ANSWER, 'the one page the user named is to be opened, and its address goes out as the model wrote it', [asked[n:], a.events])
        n = len(asked); a = ask(s, 'https://other.example/ を要約して'); check(len(asked) == n and 'neither found' in a.all('search_failed')[0]['message'], 'if it writes another, nothing is sent', a.events)
        a = ask(s, '```\ncurl https://example.com/page\n```\nを説明して'); check(len(asked) == n and not a.all('search') + a.all('search_failed'), 'one in a program is no reason to open it', a.events)
    reopens = {'\n': PAGE, PAGE: '\n</parameter>\n<parameter=goal>\nthe price\n</parameter>', '<think>': '</think>', '</think>': '<tool_call>', '<tool_call>': f'\n<function=open_page>\n<parameter=page>\n{PAGE}</parameter>\n<parameter=goal>\nthe price\n</parameter>'}
    with Server(program, make(program, d, 'reopens', 'qwen4exp', json.dumps(reopens)), os.path.join(d, 'reopens'), '--search', at, env={**direct, 'CURL_CA_BUNDLE': cert}) as s:
        def reads(how): n = len(asked); a = ask(s, f'{PAGE} を要約して', how=how); return len(asked) - n, [x.get('result', '') for x in s.get('/api/chats/' + a.id)['messages'][-1]['steps']]
        n, l = reads(''); check(n == 2 and l[1].startswith('Nothing beyond') and 'This was the last search.' in l[1] and 'No more searches' in l[2], 'a page that is opened again and adds nothing: that was the last search', [n, l])
        n, l = reads('grows'); check(n > 3 and all(f'{i * 7} yen' in l[i - 1] for i in (1, 2, 3)) and 'last search' not in l[2], 'one that has more to tell is read on', [n, l])
    few = {**json.loads(writes('鬼滅の刃の登場人物', [f'鬼滅の刃 {x} 性格 口調' for x in ('炭治郎', '善逸', '義勇')])), '</think>': '<tool_call>', '<tool_call>': '\n<function=web_search>\n<parameter=goal>\n鬼滅の刃</parameter>\n<parameter=queries>\n炭治郎 口調\n善逸 性格\n鬼滅の刃 義勇 年齢\n</parameter>'}
    with Server(program, make(program, d, 'few', 'qwen4exp', json.dumps(few)), os.path.join(d, 'few'), '--search', at, env={**direct, 'CURL_CA_BUNDLE': cert}) as s:
        n = len(asked); a = ask(s, '炭治郎、善逸、義勇の性格と口調と年齢を調べて', how='cast'); l = [x.get('result', '') for x in s.get('/api/chats/' + a.id)['messages'][-1]['steps']]; sent = [x[0]['params']['arguments']['objective'] for x in asked[n:]]
        check(len(sent) == 4 and '年齢' in sent[3] and '(炭治郎、善逸 は同じ言葉で調べてある。' in l[1], 'a second search only for the one with a new word', [sent, l])
        n = len(asked); b = ask(s, '炭治郎、善逸、義勇の物語を、性格と口調を調べて書いて', a.id, how='cast'); check(len(asked) - n < 3 and b.all('sources') and not b.all('search_failed'), 'and in a later answer what was found is used again', [[x[0]['params'] for x in asked[n:]], b.events])
    once = json.loads(writes('鬼滅の刃の登場人物', ['鬼滅の刃 炭治郎 性格 口調', '鬼滅の刃 善逸 性格 口調', '鬼滅の刃 義勇 性格 口調']))
    with Server(program, make(program, d, 'once', 'qwen4exp', json.dumps(once)), os.path.join(d, 'once'), '--search', at, env={**direct, 'CURL_CA_BUNDLE': cert}) as s:
        n = len(asked); a = ask(s, '炭治郎、善逸、義勇の性格と口調を調べて', how='cast, one word missing'); r = s.get('/api/chats/' + a.id)['messages'][-1]['steps'][0]['result']; goals = [x[0]['params']['arguments']['objective'] for x in asked[n:]]; part = lambda x: r.split(f'===== {x} =====')[1].split('=====')[0]
        check(len(goals) == 4 and goals[3] == '鬼滅の刃 義勇 口調' and a.all('search')[3]['goal'] == goals[3] and '義勇の性格は無口' in part('義勇') and '口調と一人称は「俺」' in part('義勇') and '泣き虫' not in part('義勇'), 'what was found for the others only is searched for once more, by itself, and no page about another counts', [goals, r])
    after = json.loads(writes('旅するアルマの登場人物', ['旅するアルマ 性格', '旅するアルマ ベルタ 性格']))
    with Server(program, make(program, d, 'after', 'qwen4exp', json.dumps(after)), os.path.join(d, 'after'), '--search', at, env={**direct, 'CURL_CA_BUNDLE': cert}) as s:
        a = ask(s, 'アルマ、ベルタの性格を調べて', how='named after one'); r = s.get('/api/chats/' + a.id)['messages'][-1]['steps'][0]['result']; part = lambda x: r.split(f'===== {x} =====')[1].split('=====')[0]
        check('のんき' in part('アルマ') and '几帳面' not in part('アルマ') and '几帳面' in part('ベルタ') and 'のんき' not in part('ベルタ'), 'a page stands under the one it is about, though the work is named after another', r)
        check('語尾にゾ' not in r, 'one about somebody else of the work under nobody', r); check('雨の日' in part('アルマ'), 'and one about both stays', r)
    with Server(program, make(program, d, 'lines', 'qwen4exp', writes('星の船 アキラとアキラコの性格', ['星の船 アキラ 性格', '星の船 アキラコ 性格'])), os.path.join(d, 'lines'), '--search', at, env={**direct, 'CURL_CA_BUNDLE': cert}) as s:
        n = len(asked); a = ask(s, '「星の船」のアキラとアキラコの性格の違いを調べて', how='one page for all'); r = s.get('/api/chats/' + a.id)['messages'][-1]['steps'][0]['result']
        check(len(asked) - n == 2, 'a name that holds another is looked up, too', r); check('冷静。\n年は19歳' in part('アキラ') and '44歳' not in part('アキラ') and '気まぐれ。\n年は44歳' in part('アキラコ') and '19歳' not in part('アキラコ'), 'of a page about several each has his own lines', r)
        check('71歳' in part('誰のことか不明') and r.count('71歳') == 1, 'and what is not clearly about one of them is shown as that', r)
    more = {**few, '<tool_call>': few['<tool_call>'].replace('炭治郎 口調\n善逸 性格\n鬼滅の刃 義勇 年齢', '鬼滅の刃 善逸 33番目の説明')}
    with Server(program, make(program, d, 'more', 'qwen4exp', json.dumps(more)), os.path.join(d, 'more'), '--search', at, env={**direct, 'CURL_CA_BUNDLE': cert}) as s:
        n = len(asked); a = ask(s, '炭治郎、善逸、義勇の性格と口調を調べて', how='cast'); l = [x.get('result', '') for x in s.get('/api/chats/' + a.id)['messages'][-1]['steps']]
        check(len(asked) - n == 3 and '33番目' not in l[0] and '33番目' in l[1] and l[1].startswith('===== 善逸 ====='), 'what was fetched and had no room is shown without asking the service again', [len(asked) - n, l])
    with Server(program, make(program, d, 'nobody', 'qwen4exp', writes('架空院太郎丸 経歴', ['架空院太郎丸 経歴'])), os.path.join(d, 'nobody'), '--search', at, env={**direct, 'CURL_CA_BUNDLE': cert}) as s:
        for how, why in (('empty', '調べましたが、'), ('', '調べましたが、'), ('broken', '架空院太郎丸 のことは調べられませんでした。')):
            n = len(asked); a = ask(s, '架空院太郎丸は誰？', how=how); check(a.text.startswith(why) and '架空院太郎丸 のこと' in a.text and '分かりました' not in a.text and len(asked) > n, f'nothing about whom he asks for ({how}): not made up', a.events)
    with Server(program, make(program, d, 'neither', 'qwen4exp', writes('炭治郎と善逸の設定', ['炭治郎: 鬼滅の刃 性格', '善逸: 鬼滅の刃 性格'])), os.path.join(d, 'neither'), '--search', at, env={**direct, 'CURL_CA_BUNDLE': cert}) as s:
        a = ask(s, '炭治郎、善逸は誰？', how='two ways'); check('調べられませんでした。' in a.text and '調べましたが' not in a.text and len(a.all('search_failed')) == 2, 'two that failed in different ways were not looked up', a.events)
    # The words of an earlier search once more: the model reads which sources they gave, and never that nothing was searched for.
    SHINOBU = writes('胡蝶しのぶの設定', ['胡蝶しのぶ 鬼滅の刃 性格 口調'])
    with Server(program, make(program, d, 'follows', 'qwen4exp', SHINOBU), os.path.join(d, 'follows'), '--search', at, env={**direct, 'CURL_CA_BUNDLE': cert, 'TZ': 'AAA+12'}) as s:
        def more(text): n = len(asked); b = ask(s, text, a.id, how='cast'); return b, s.get('/api/chats/' + a.id)['messages'][-1]['steps'], len(asked) - n, [x['n'] for y in b.all('sources') for x in y['sources']]
        a = ask(s, '胡蝶しのぶの公式の設定を調べて', how='cast'); check(len(a.all('sources')[0]['sources']) == 2 and a.text == '分かりました [1]。', 'a first question about a person', a.events)
        for text in ('もっと詳しく調べて', 'もう一度調べて'): b, l, n, got = more(text); check(n == 0 and got == [1, 2] and b.text == '分かりました [1]。' and not b.all('search_failed') and l[0]['result'].startswith('These words were searched for already: sources [1], [2] above. ') and '根拠に答え' in l[0]['result'] and 'Nothing' not in l[0]['result'] and len(l) == 2, f'{text}: the same day, answered from the sources that are there', [n, b.events, l])
        s.end(); s.env['TZ'] = 'AAA-12'; s.start(); b, l, n, got = more('もう一度、詳しく調べて'); check(n == 1 and got == [1, 2] and b.text == '分かりました [1]。' and not b.all('search_failed') and '「私 笑顔 毒」' in l[0]['result'], 'another day: searched for again', [n, b.events, l])
        b, l, n, got = more('さらに詳しく調べて'); check(n == 0 and got == [1, 2] and b.text == '分かりました [1]。', 'and not a second time on that day', [n, b.events, l])
        b, l, n, got = more('冨岡義勇の公式の設定を調べて'); check(n == 0 and got == [] and 'for another question. They gave the sources [1], [2] above. Write 2 or 3' in l[0]['result'] and '冨岡義勇' in l[0]['result'] and 'from these sources as far as' in l[1]['result'], 'for somebody else they are not sent, and the model hears the question once more', [n, b.events, l])
    with Server(program, make(program, d, 'short', 'qwen4exp', SHINOBU), os.path.join(d, 'short'), '--search', at, '--ctx', '4096', env={**direct, 'CURL_CA_BUNDLE': cert}) as s:
        a = ask(s, '胡蝶しのぶの公式の設定を調べて', how='cast'); s.say(a.id, 'きのうはとても楽しかった。' * 90, search=True); n = len(asked); b = ask(s, 'もっと詳しく調べて', a.id, how='cast'); check(len(asked) == n + 1 and b.done['used'] < b.done['total'] and [x['n'] for x in b.all('sources')[0]['sources']] == [1, 2] and b.text == '分かりました [1]。', 'results that the model no longer has before it are searched for again', [len(asked) - n, b.events])
    again = {**json.loads(SHINOBU), '</think>': '<tool_call>', '<tool_call>': '\n<function=web_search>\n<parameter=goal>\n胡蝶しのぶの設定</parameter>\n<parameter=queries>\n胡蝶しのぶ 鬼滅の刃 性格 口調\n</parameter>'}
    with Server(program, make(program, d, 'again', 'qwen4exp', json.dumps(again)), os.path.join(d, 'again'), '--search', at, env={**direct, 'CURL_CA_BUNDLE': cert}) as s:
        n = len(asked); a = ask(s, '胡蝶しのぶの公式の設定を調べて', how='cast'); l = [x.get('result', '') for x in s.get('/api/chats/' + a.id)['messages'][-1]['steps']]
        check(len(asked) == n + 1 and len(l) > 2 and l[1].startswith('These words were searched for already: sources [1], [2] above. Answer from them.') and 'Do not search again.' in l[2] and len(a.all('sources')) == 1 and not a.all('search_failed'), 'the same words again in one answer: not sent, and the model reads which sources they gave', [len(asked) - n, l])
    names = list(CAST)[:5]; tale = '、'.join(names) + 'が出てくる短い物語を書いて。'; order = '公式の設定を調べてから'; words = lambda sent: [x for y in sent for x in (y['objective'], *y['search_queries'])]
    a, r, sent = story('plain', '鬼滅の刃 登場人物の性格', [f'鬼滅の刃 {x} 性格 口調' for x in names] + ['鬼滅の刃 公式 キャラクター', '炭治郎 義勇 関係'], tale + order)
    check(sorted(x['objective'] for x in sent) == sorted(f'鬼滅の刃 {x} 性格 口調' for x in names) and all(x['search_queries'] == [x['objective']] for x in sent), 'a story for which the user says to search: a search for each, whose lines are not marked', sent)
    check([x for x, _ in parts(r)] == names and all(f'「{CAST[x]}」' in t and not any(f'「{CAST[y]}」' in t for y in names if y != x) for x, t in parts(r)) and '、'.join(names) + ' は別々のもの' in r and 'まだ検索' not in r, 'under the names of the question', r)
    a, r, sent = story('goal', '鬼滅の刃の炭治郎、禰豆子、善逸、伊之助、義勇の性格', ['鬼滅の刃 炭治郎 性格', '禰豆子 善逸 口調'], tale + order)
    check(sorted(x['objective'] for x in sent) == sorted(['鬼滅の刃 炭治郎 性格'] + [f'{x} 鬼滅の刃 性格' for x in names[1:]]) and [x for x, _ in parts(r)] == names, 'who has no line gets one of the words of the goal', sent)
    a, r, sent = story('left', '鬼滅の刃 登場人物の性格', [f'鬼滅の刃 {x} 性格' for x in names[:3]] + ['Demon Slayer Inosuke 炭治郎'], tale + order)
    check(len(sent) == 3 and not any('義勇' in x or '伊之助' in x for x in words(sent)) and [x for x, _ in parts(r)] == names[:3] and '(伊之助、義勇 はまだ検索していない' in r, 'the service never hears a name that only the user wrote, and the model is told who is left', [sent, r[-900:]])
    check('These words were searched for already' in r, 'and made to go on, though it would have answered', r)
    def call(*l): return '\n<function=web_search>\n<parameter=goal>\n鬼滅の刃の口調</parameter>\n<parameter=queries>\n' + '\n'.join(l) + '\n</parameter>'
    for title, start, then, want in [
        ('nobody is searched for twice about how he speaks, whatever other words stand around it', ['鬼滅の刃 炭治郎 性格 口調', '鬼滅の刃 善逸 性格 口調'], ['鬼滅の刃 炭治郎 一人称 話し方', '鬼滅の刃 善逸 一人称 話し方 詳細'], ['鬼滅の刃 炭治郎 性格 口調', '鬼滅の刃 善逸 性格 口調']),
        ('but once if the first search did not ask for it', ['鬼滅の刃 炭治郎 性格', '鬼滅の刃 善逸 性格'], ['鬼滅の刃 炭治郎 語尾', '鬼滅の刃 善逸 語尾'], ['鬼滅の刃 炭治郎 性格', '鬼滅の刃 善逸 性格', '鬼滅の刃 炭治郎 語尾', '鬼滅の刃 善逸 語尾'])]:
        x = {**json.loads(writes('鬼滅の刃の性格', start)), '</think>': '<tool_call>', '<tool_call>': call(*then)}; name = f'limit{len(want)}'
        with Server(program, make(program, d, name, 'qwen4exp', json.dumps(x)), os.path.join(d, name), '--search', at, env={**direct, 'CURL_CA_BUNDLE': cert}) as s:
            n = len(asked); a = ask(s, '炭治郎、善逸が出てくる短い物語を書いて。' + order, how='cast'); l = [x.get('result', '') for x in s.get('/api/chats/' + a.id)['messages'][-1]['steps']]; sent = [x[0]['params']['arguments']['objective'] for x in asked[n:]]
            check(sorted(sent) == sorted(want) and (len(want) > 2 or any('炭治郎、善逸 はもう検索しない' in x for x in l)), title, [sent, l])
    left = {**json.loads(writes('鬼滅の刃の性格', ['鬼滅の刃 炭治郎 性格 口調'])), '</think>': '<tool_call>', '<tool_call>': '\n<function=web_search>\n<parameter=goal>\n鬼滅の刃の口調</parameter>\n<parameter=queries>\n鬼滅の刃 義勇 性格 口調\n</parameter>'}
    with Server(program, make(program, d, 'alike', 'qwen4exp', json.dumps(left)), os.path.join(d, 'alike'), '--search', at, env={**direct, 'CURL_CA_BUNDLE': cert}) as s:
        a = ask(s, '炭治郎、義勇が出てくる短い物語を書いて。' + order, how='cast'); l = [x.get('result', '') for x in s.get('/api/chats/' + a.id)['messages'][-1]['steps']]
        check(l.pop(1).startswith('These words were searched for already'), 'made to go on, it says the same once more', l)
        check(len(l) > 1 and all('口調と一人称は「俺」である。' in x and f'===== {n} =====' in x for x, n in zip(l, ('炭治郎', '義勇'))), 'what is true of two in the same words is shown for both, also if one is looked up later', l)
    left = {**json.loads(writes('鬼滅の刃 登場人物の性格', [f'鬼滅の刃 {x} 性格' for x in names[:3]])), '</think>': '<tool_call>', '<tool_call>': '\n<function=web_search>\n<parameter=goal>\n鬼滅の刃の年齢</parameter>\n<parameter=queries>\n鬼滅の刃 炭治郎 年齢\n鬼滅の刃 善逸 年齢\n</parameter>'}
    with Server(program, make(program, d, 'twice', 'qwen4exp', json.dumps(left)), os.path.join(d, 'twice'), '--search', at, env={**direct, 'CURL_CA_BUNDLE': cert}) as s:
        a = ask(s, tale + order, how='cast'); l = [x.get('result', '') for x in s.get('/api/chats/' + a.id)['messages'][-1]['steps']]
        check(l.pop(1).startswith('These words were searched for already'), 'made to go on, it says the same once more', l)
        check(len(l) > 1 and '(伊之助、義勇 はまだ検索していない' in l[0] and '===== 善逸 =====' in l[1] and not any('まだ検索' in x for x in l[1:]), 'who is left is asked for once: a model that then searches for others is not told again', l)
    a, r, sent = story('none', 'Demon Slayer characters', ['Kimetsu no Yaiba cast', 'Demon Slayer personality'], tale + order, '')
    check(sent == [{'objective': 'Demon Slayer characters', 'search_queries': ['Kimetsu no Yaiba cast', 'Demon Slayer personality']}] and not parts(r) and 'leave out what the question is about' in r and '、'.join(names) + ' という名前ではまだ検索していない' in r, 'nor if the model names nobody, though it was told: then its one search stays as it is', [sent, r])
    typed = '善逸は雷の呼吸を使うとても臆病な剣士だけれど眠ると誰よりも強くなる'; a, r, sent = story('typed', '鬼滅の刃 性格', ['鬼滅の刃 炭治郎 性格', typed, '鬼滅の刃 義勇 性格'], f'炭治郎、善逸、義勇の物語を書いて。{typed}。{order}')
    check(sorted(x['objective'] for x in sent) == ['鬼滅の刃 炭治郎 性格', '鬼滅の刃 義勇 性格'] and '(善逸 はまだ検索していない' in r, 'a line that copies the user is not sent, and he counts as not looked up', [sent, r[-900:]])
    a, r, sent = story('many', '鬼滅の刃 性格', [f'鬼滅の刃 {x} 性格' for x in CAST], '、'.join(CAST) + 'の性格を調べて'); check(len(sent) == 7 and [x for x, _ in parts(r)] == list(CAST)[:7] and '(天元、無一郎 はまだ検索していない' in r, 'seven at once here too', [sent, r[-900:]])
    a, r, sent = story('all', '鬼滅の刃 登場人物', ['鬼滅の刃 キャラクター 一覧', '鬼滅の刃 性格'], '鬼滅の刃のキャラを調べて、物語を書いて', ''); check([x['search_queries'] for x in sent] == [['鬼滅の刃 キャラクター 一覧', '鬼滅の刃 性格']] and not parts(r) and 'まだ検索' not in r, 'without names nothing is divided', [sent, r])
    a, r, sent = story('quiet', '鬼滅の刃 性格', names, tale, ''); b, r, sent2 = story('quiet2', '果物', names, 'りんご、みかん、バナナが好きです。', ''); check(not sent + sent2 and not a.all('search') + b.all('search'), 'and a list alone is no reason to search', [sent, sent2])
    s, names, one = several(9)
    with s: a, r, sent = one(); check(len(sent) == 7 and [x for x, _ in parts(r)] == names[:7] and '(天元、無一郎 はまだ検索していない' in r and all(tokens(t) < 700 for _, t in parts(r)), 'of nine, seven at once, and the model is told who is left', r)
    n = len(asked)
    with Server(program, pack, os.path.join(d, 'b'), '--search', at, env=direct) as s: failure('a certificate nobody vouches for is refused', ask(s), '60')
    with Server(program, pack, os.path.join(d, 'b'), '--search', at.replace('https', 'http'), env=direct) as s: failure('nothing goes out without encryption', ask(s), 'curl')
    with Server(program, make(program, d, 'copies', 'qwen4exp', COPIES), os.path.join(d, 'c'), '--search', at, env={**direct, 'CURL_CA_BUNDLE': cert}) as s:
        a = ask(s, '人口は何人？'); failure('a model that copies the question searches for nothing', a, '自分で'); m = s.get('/api/chats/' + a.id)['messages'][-1]; check(len(m['steps']) == 4 and all('names, products' in m['steps'][i]['result'] for i in (0, 1)) and 'Do not search again' in m['steps'][2]['result'], 'though it was told twice and tried again', m)
    check(len(asked) == n, 'the service heard nothing of these')
    with Server(program, make(program, d, 'pieces', 'qwen4exp', PIECES), os.path.join(d, 'e'), '--search', at, env={**direct, 'CURL_CA_BUNDLE': cert}) as s:
        add = lambda t: [json.loads(s.ask('POST', '/api/files', {'name': 'a.txt', 'text': t})[1])['id']]; sent = lambda t: list(s.listen('/api/send', {'chat': '', 'text': '東京の人口は？', 'files': add(t), 'options': {'temperature': 0, 'search': True}})); heard = lambda: json.dumps([x[0]['params']['arguments'] for x in asked[n:]], ensure_ascii=False)
        sent('担当 山田'); check('7788 担当 5544' in heard(), 'numbers that are nobody\'s are searched for', heard()); n = len(asked)
        a = sent('担当 山田\n電話 06-5544-7788\n'); check(not re.search('5544|7788', heard()), 'pieces of a telephone number in a file are not', [heard(), a]); n = len(asked)
        a = ask(s, '東京の人口は？ 06-5544-7788'); m = s.get('/api/chats/' + a.id)['messages'][-1]; ask(s, '人口は何人？', a.id); check(not re.search('5544|7788', heard()) and '送っていない' in m['steps'][-2]['result'], 'nor of one in this message or an earlier one, and the model is told', [heard(), m]); n = len(asked)
    call = '\n<function=web_search>\n<parameter=about>\n東京\n</parameter>\n<parameter=goal>\n東京の人口\n</parameter>\n<parameter=queries>\n東京 人口\n</parameter>\n</function>\n'; steps = '調べる\nまとめる'
    works = make(program, d, 'works', 'qwen4exp', json.dumps({'\n': steps, steps: '\n</parameter>', '<think>': '</think>', '</think>': ['<tool_call>', 'できました。'], '<tool_call>': call, call: '</tool_call>', '</tool_call>': '<|im_end|>', 'できました。': '<|im_end|>'})); go = {'agent': True, 'search': True, 'temperature': 0}; env = {**direct, 'CURL_CA_BUNDLE': cert}
    with Server(program, works, os.path.join(d, 'w'), '--search', at, env=env) as s:  # the agent, when the service refuses more
        more = lambda: Answer(list(s.listen('/api/send', {'chat': a.id, 'more': True, 'options': go}))); last = lambda: s.get('/api/chats/' + a.id)['messages'][-1]; said = lambda m: ''.join(x.get('say', '') for x in m['agent']['log'])
        mood = 'limit long'; a = send(s, text='東京の人口をネットで調べて。', new=True, **go); check(a.done['agent'] == 'ask', 'its plan comes first', a.done); n = len(asked); b = more(); m = last()
        check(b.done['agent'] == 'search' and b.done['more'] and m['agent']['state'] == 'search' and '約5分後に' in said(m) and [x['state'] for x in m['agent']['plan']] == ['now', 'open'] and len(asked) == n + 1, 'the agent stops and says until when, instead of going on without what it needs', [b.done, m]); check(s.get('/api/chats')[0].get('agent') == 'search', 'the list shows that it waits')
        b = more(); check(b.done['agent'] == 'search' and len(asked) == n + 1, 'too early, it stops again', b.done)
        first = a; a = send(s, text='大阪の人口をネットで調べて。', new=True, **go); more(); heard = len(asked); s.ask('POST', '/api/agent', {'chat': a.id, 'do': 'steer', 'text': '検索なしで進めて'}); b = more(); check(b.done['agent'] == 'done' and len(asked) == heard and len(last()['searches']) == 1 and 'ネットからは何も取れていません' in last()['text'], 'or without a search, if he says so', [b.done, last(), len(asked) - heard])
        heard = len(asked); a = send(s, text='大阪の人口のまとめを作って。', new=True, **go); b = more(); m = last(); check(b.done['agent'] == 'done' and len(asked) == heard and [x['state'] for x in m['agent']['plan']] == ['done', 'done'] and '同じ操作' not in said(m), 'what does not need the web goes on without it once the service refuses', [b.done, len(asked) - heard, m['agent'], m['text']])
        a = first; s.end(); s.start(); mood = ''; b = more(); m = last(); check(b.done['agent'] == 'done' and m['sources'] and len(asked) > n + 1, 'later it goes on from there', [b.done, m]); n = len(asked)
    with Server(program, pack, os.path.join(d, 'b'), '--search', 'off') as s: check(s.get('/api/status')['search'] is False and ask(s).text == ANSWER, 'switched off')
    check(len(asked) == n, 'the service heard nothing of these')
sys.exit(check.bad != 0)
