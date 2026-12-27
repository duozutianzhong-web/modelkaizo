# One long talk about a story, 16 turns with corrections, against a real model; work, persons and pages are made up. To be read by a person: LOG gets all answers,
# the kinds of events ("cut": the program ended an answer that went round), the searches and what changed in the notes. Linux, needs openssl; about 10 minutes without thinking.
# python story.py PROGRAM MODEL EFFORT(off, low, high) LOG SEED TURNS(1 to 16) TEMPERATURE (0.7 is what the program takes for Qwen4 by itself)
import http.server, json, os, re, shutil, ssl, subprocess, sys, tempfile, threading, time
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')); from tools import Server
WORK = '鐘鳴り島の郵便局'
CAST = {
 'ミナセ': 'ミナセは「鐘鳴り島の郵便局」の主人公である。17歳の少女で、新米の配達員。一人称は「あたし」。性格は早とちりで明るい。高い所が苦手。左の手首に赤い組みひもを巻いている。',
 'トウリ': 'トウリは「鐘鳴り島の郵便局」の登場人物である。24歳の青年で、先輩の配達員。一人称は「僕」。誰にでも敬語で話す。右の耳が聞こえない。ミナセの教育係である。甘い物が好き。',
 'ガンジ': 'ガンジは「鐘鳴り島の郵便局」の登場人物である。61歳の男で、郵便局長。一人称は「わし」。無口で、怒ると鐘を磨く。昔は灯台守だった。シズクの祖父である。',
 'シズク': 'シズクは「鐘鳴り島の郵便局」の登場人物である。12歳の少女で、ガンジの孫。一人称は「私」。口調は大人びている。泳ぎが得意。ミナセを「ミナセさん」と呼ぶ。',
 'クロガネ': 'クロガネは「鐘鳴り島の郵便局」の登場人物である。島の外から来た手紙泥棒で、34歳の男。一人称は「俺」。口調は乱暴。火を怖がる。昔、トウリの兄と友達だった。'}
TALK = [
 f'「{WORK}」という作品のミナセ、トウリ、ガンジ、シズク、クロガネについて調べて、性格と口調と関係をまとめて',
 'この5人で物語を書いて。嵐の夜、郵便局に宛名のない手紙が一通届くところから。600字くらいで',
 '続きを書いて。クロガネがその手紙を盗みに来る',
 '違う、設定が違う。クロガネは火を怖がるんだよ。それに合わせて今の場面を書き直して',
 '続き。ミナセとトウリが灯台までクロガネを追いかける。トウリのしゃべり方に気をつけて',
 'その場面を書き直して。灯台の上に登るのはミナセじゃなくてシズクにして',
 '物語だけ書いて。説明や前置きはいらない。続きで、シズクとクロガネが灯台の上で話す',
 'トウリの兄の名前はハヤテにする。ハヤテは三年前に海で行方不明になった。これを入れて続きを書いて',
 'トウリの耳が聞こえないのは右と左どっちだった？',
 '続き。ガンジが郵便局で一人、鐘を磨いている場面。会話なしで短く',
 'やっぱり、さっき決めたトウリの兄の名前はハヤテじゃなくてナギトに変えて、ガンジの場面のあとに、ナギトの手紙をトウリが読む場面を書いて',
 '違う。ナギトは死んでない、行方不明のまま。その場面だけ書き直して',
 '続き。クロガネがみんなに謝る場面。5人全員にひとことずつしゃべらせて',
 '最後の場面を書いて。朝、ミナセが宛名のない手紙を配達に行く。300字くらいで',
 'ここまでのあらすじを5行でまとめて',
 '登場人物の一覧を、年齢と一人称もつけて書いて。変えた設定も入れて']
asked = []; SEED = int(sys.argv[5]); TALK = TALK[:int(sys.argv[6])]
class Web(http.server.BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'
    def log_message(s, *_): pass
    def do_POST(s):
        q = json.loads(s.rfile.read(int(s.headers['Content-Length']))); a = q['params'].get('arguments', {}); asked.append((q['params'].get('name'), a)); w = json.dumps(a, ensure_ascii=False)
        about = [k for k in CAST if k in w]
        r = [{'url': f'https://island.example/{i}', 'title': f'{k} - {WORK}', 'publish_date': '2026-08-01', 'excerpts': [f'# {k}\n{CAST[k]}']} for i, k in enumerate(CAST) if k in about]
        if not about: r = [{'url': 'https://island.example/', 'title': WORK, 'publish_date': '2026-08-01', 'excerpts': [f'# {WORK}\n離島の郵便局を舞台にした物語である。登場人物はミナセ、トウリ、ガンジ、シズク、クロガネ。']}]
        b = json.dumps({'jsonrpc': '2.0', 'id': q.get('id'), 'result': {'structuredContent': {'results': r}}}).encode(); s.send_response(200); s.send_header('Content-Type', 'application/json'); s.send_header('Content-Length', str(len(b))); s.end_headers(); s.wfile.write(b)
program, model, effort, log = sys.argv[1:5]; d = tempfile.mkdtemp(); vault = os.path.join(d, 'ノート'); os.makedirs(vault); open(os.path.join(vault, '買い物.md'), 'w', encoding='utf-8').write('# 買い物\n\n- 牛乳\n- 電池\n')
key, cert = os.path.join(d, 'key'), os.path.join(d, 'cert'); subprocess.run(['openssl', 'req', '-x509', '-newkey', 'ec', '-pkeyopt', 'ec_paramgen_curve:prime256v1', '-nodes', '-keyout', key, '-out', cert, '-days', '2', '-subj', '/CN=localhost', '-addext', 'subjectAltName=DNS:localhost'], check=True, capture_output=True)
web = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Web); web.daemon_threads = True; tls = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); tls.load_cert_chain(cert, key); web.socket = tls.wrap_socket(web.socket, server_side=True); threading.Thread(target=web.serve_forever, daemon=True).start()
env = {'NO_PROXY': 'localhost', 'no_proxy': 'localhost', 'CURL_CA_BUNDLE': cert, 'SSL_CERT_FILE': cert}
def notes(): return {os.path.relpath(os.path.join(a, y), vault): open(os.path.join(a, y), encoding='utf-8').read() for a, dirs, l in os.walk(vault) for y in l if y.endswith('.md')}
out = open(log, 'w', encoding='utf-8'); say = lambda *x: print(*x, file=out, flush=True)
try:
    with Server(program, model, os.path.join(d, 'chats'), '--search', f'https://localhost:{web.server_port}/mcp', '--ram', '9', threads=4, env=env) as s:
        s.me = json.loads(s.ask('POST', '/api/enter', {'code': re.findall(r'#code=(\w+)', s.words())[-1]})[1])['secret']; code, r = s.ask('POST', '/api/notes', {'path': vault, 'folder': 'modelkaizo'}); assert code == 200, r; time.sleep(3); id = ''; was = notes()
        for n, x in enumerate(TALK, 1):
            had = len(asked); t = time.time()
            try:
                a = s.say(id, x, notes=True, search=True, effort=effort, seed=SEED, temperature=float(sys.argv[7])); id = a.id; text = ''
                for e in a.events: text = text + e['delta'] if e['type'] == 'text' else text[:len(text) - len(e['text'])] if e['type'] == 'cut' else text  # as the page shows it: what went round is taken back
                thought = a.thought
            except Exception as e: a = None; text = f'BROKE OFF {e!r}'; thought = ''
            say(f'\n===== {n} ({time.time() - t:.0f} s, {len(text)} letters, thought {len(thought)}) {x}\n{text}')
            if a:
                kinds = {}
                for e in a.events: kinds[e['type']] = kinds.get(e['type'], 0) + 1
                say('  -- events:', kinds, '| searches shown:', json.dumps([(e.get('goal'), 'notes' if e.get('notes') else 'web') for e in a.all('search')], ensure_ascii=False)[:500])
            for name, arg in asked[had:]: say('  -- sent:', name, json.dumps(arg, ensure_ascii=False)[:300])
            if n == 1: time.sleep(60)
            now = notes()
            for f in sorted(set(was) | set(now)):
                if was.get(f) != now.get(f): say(f'  -- note {f}: ' + ('GONE' if f not in now else 'new' if f not in was else 'changed') + '\n' + now.get(f, '')[:1500])
            was = now
        time.sleep(30); now = notes(); say('\n===== notes at the end:', sorted(now)); [say(f'--- {f}\n{now[f]}') for f in now if was.get(f) != now[f]]; say('finished')
finally: shutil.rmtree(d, ignore_errors=True)
