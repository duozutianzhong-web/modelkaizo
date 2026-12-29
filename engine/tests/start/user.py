# What somebody does with a new version, with real models from the net (5GB) and real archives: user.py NEW_ARCHIVES NEW OLD_ARCHIVES OLD TRIAL OTHER_FOLDER PICTURES
# `fresh`: the archive is unpacked and opened, a model is loaded from the first page into another folder (on Windows by the button of drive D:, whose
# folder is OTHER_FOLDER), it is talked to, a second one is put in from a file, then back to the first one, which is deleted at last.
# `known`: OLD with a real model, conversations and settings changes itself for NEW by a click on the page; a stand-in for GitHub offers it, made with TRIAL.
# Tells how long each step took, how fast the answers came and how much memory the program had. For a computer that is thrown away, as install.py, whose parts it uses.
import ast, hashlib, json, os, re, shutil, sys, threading, time, traceback, types, urllib.request
import psutil
new_at, NEW, old_at, OLD, trial, other, pictures = sys.argv[1:8]; sys.argv[1:] = [new_at, NEW]; here = os.path.dirname(os.path.abspath(__file__)); start = time.time(); os.makedirs(pictures, exist_ok=True); other = os.path.abspath(other); pictures = os.path.abspath(pictures)
i = types.ModuleType('install'); i.__file__ = os.path.join(here, 'install.py'); code = ast.parse(open(i.__file__, encoding='utf-8').read())  # a program itself; what it does begins with the checksums
code.body = code.body[:next(n for n, x in enumerate(code.body) if isinstance(x, ast.Assign) and getattr(x.targets[0], 'id', '') == 'sums')]; exec(compile(code, i.__file__, 'exec'), i.__dict__)
i.newest = i.release_notes.read(); check, windows, home = i.check, i.windows, i.home; GEMMA = 'gemma-4-E2B_q4_0-it'; SECOND = 'SmolLM2-135M-Instruct-Q8_0'
ITS = {GEMMA + '.mkp', GEMMA + '.mkp.guess'}  # the second one guesses its next words
FROM = f'https://huggingface.co/bartowski/SmolLM2-135M-Instruct-GGUF/resolve/main/{SECOND}.gguf'

class Memory(threading.Thread):  # the most that the program and those it has started had at once
    def __init__(s): super().__init__(daemon=True); s.most = 0; s.start()
    def run(s):
        while True:
            now = 0
            for p in psutil.process_iter(['name']):
                try: now += p.memory_info().rss if p.info['name'] == i.NAME else 0
                except psutil.Error: pass
            s.most = max(s.most, now); time.sleep(0.2)
    def take(s): r = s.most; s.most = 0; return f'{r / 1e9:.2f} GB'
memory = Memory()
def tell(what, since): print(f'       {time.time() - start:6.0f} s  {what}: {time.time() - since:.1f} s, at most {memory.take()}', flush=True)

class Visit(i.Visit):
    shots = 0
    def __init__(s, browser, version):
        t = time.time(); super().__init__(browser, version); s.p.on('dialog', lambda d: d.accept()); s.p.wait_for_function('typeof info == "object" && info.version', timeout=120000); tell('open', t)
    def shot(s, name): Visit.shots += 1; s.p.screenshot(path=os.path.join(pictures, f'{Visit.shots:02} {name}.png'))
    def ask(s, question, within=300):
        t = time.time(); n = s.p.locator('.bot').count(); s.p.is_visible('#effort') and s.p.select_option('#effort', 'off'); s.p.fill('#text', question); s.p.click('#go'); check.now('the answer to ' + question, within + 60)
        s.p.wait_for_function('n => document.querySelectorAll(".bot").length > n && !document.body.classList.contains("busy")', arg=n, timeout=within * 1000); last = s.p.locator('.bot').last; said = last.locator('.body').inner_text().strip(); pace = re.search(r'毎秒([\d.]+)トークン', last.inner_text())
        check(len(set(said)) > 5 and '\ufffd' not in said and not s.wrong, f'an answer to {question}', [said, s.wrong]); tell(f'{len(said)} characters, {pace[1] if pace else "?"} tokens/s, {said[:70]!r}', t); return said
    def there(s, *questions): s.p.wait_for_function('q => q.every(x => document.querySelector("#msgs").innerText.includes(x)) && document.querySelectorAll(".bot .body").length == q.length', arg=questions); seen = s.p.inner_text('#msgs'); check(True, "the conversation is still there"); return seen
    def models(s): return {m['id']: m for m in s.p.evaluate('get("/api/models")')['list']}
    def settled(s, name, within):  # that model is in use, and one can write
        check.now(name, within + 60); s.p.wait_for_function('n => info.model && !info.none && !info.job && document.querySelector("#text").offsetParent && owned?.list.some(m => m.used && (m.name == n || m.id == n))', arg=name, timeout=within * 1000)
    def tab(s, id): s.p.click('#set') if not s.p.evaluate('document.querySelector("#panel").open') else None; s.p.is_visible('#models') or s.p.click('#parts [data-part=models]'); s.p.click('#tab-' + id)
    def does(s, name, what):  # a button of a model, which can stand behind 「ほかの操作」
        s.tab('here'); its = s.p.locator('#modellist > li', has_text=name); its.first.wait_for(); b = its.get_by_role('button', name=re.compile(what)); b.count() or its.get_by_role('button', name=re.compile('ほかの操作')).click(); b.first.click()
def files(d): return i.tree(d) if os.path.isdir(d) else []

def fresh(p):
    i.port = 8080; whole = open(os.path.join(new_at, i.archive), 'rb').read(); check.now('the list of all files', 600); before = i.files(); t = time.time(); i.unpack(whole, bare=True); tell('unpacked', t); models = os.path.join(other, GEMMA + '.mkp')
    with Visit(p.chromium, NEW) as v:
        v.p.locator('#nomodel h2', has_text='はじめに、モデルを選びます').wait_for(); v.shot('empty'); lies = v.p.locator('#nomodel .lies'); lies.locator('summary').click()
        if windows: lies.get_by_role('button', name=re.compile(f'^{re.escape(other[:2])} に置く')).click()
        else: lies.locator('input').fill(other); lies.get_by_role('button', name='ここにする').click()
        lies.locator('summary', has_text='モデルの保存先: ' + other).wait_for(); check(True, 'another folder for the models'); v.shot('folder'); t = time.time(); v.p.locator('#nomodel li', has_text='Gemma 4 E2B').get_by_role('button', name=re.compile('ダウンロード')).click(); v.settled(GEMMA, 1200); tell('Gemma 4 E2B is loaded and open', t)
        got = files(other); check(set(got) == ITS and not files(os.path.join(home, 'models')), 'it lies there alone', got); v.shot('ready')
        A = ['虹はなぜ見えるのですか？', '面接の前に緊張しない方法を3つ教えてください。', 'Pythonで、リストの中央値を返す関数を書いてください。']; [v.ask(q) for q in A]; v.p.click('#new')
        B = ['灯台守と迷子の猫の短い物語を書いてください。', '結末を明るくして、最初から書き直してください。']; one, two = (v.ask(q, 600) for q in B); check(one != two, 'the story is written again', two); plan = re.compile(r'^メモ。|おかしかった点|^秘密[：:]|場面設定|場面構成|執筆開始|隠していること|誰に何を隠すか|^[^\n]*\t[^\n]*一人称|^queries:|^ウェブ検索', re.M); check(not plan.search(one) and not plan.search(two), 'and what was planned or looked for is in neither', f'{one[:600]}\n---\n{two[:600]}'); v.shot('story')
        own = os.path.join(other, SECOND + '.gguf'); urllib.request.urlretrieve(FROM, own); t = time.time(); v.tab('file'); v.p.fill('#ownpath', own); v.p.click('#ownuse'); v.settled(SECOND, 600); tell('the second model is in use', t); v.shot('second'); v.p.evaluate('document.querySelector("#panel").open && panel(false)'); v.p.click('#new'); v.ask('What is the capital of France? Answer in one sentence.')
        t = time.time(); v.does('Gemma 4 E2B', '使う$'); v.settled(GEMMA, 600); tell('back to the first one', t); v.p.evaluate('document.querySelector("#panel").open && panel(false)')
    with Visit(p.chromium, NEW) as v:
        chats = v.p.locator('#list .open'); check(chats.count() == 3, 'three conversations', chats.count()); chats.nth(2).click(); v.there(*A); v.ask('その2番目を、もう少し詳しく教えてください。'); v.p.locator('#list .open').nth(1).click(); m = v.models(); check(m[GEMMA]['used'] and m[SECOND]['whole'] and set(files(other)) == ITS | {SECOND + '.mkp', SECOND + '.gguf'}, 'both models are where they were', [m, files(other)])
        t = time.time(); v.does('Gemma 4 E2B', '消す$'); v.p.wait_for_function('n => !owned.list.some(m => m.id == n && m.there) && !info.job', arg=GEMMA, timeout=120000); tell('the first one is deleted', t); v.shot('deleted')
    with Visit(p.chromium, NEW) as v:
        check(v.p.locator('#list .open').count() == 3 and set(files(other)) == {SECOND + '.mkp', SECOND + '.gguf'} and GEMMA not in [k for k, x in v.models().items() if x['there']], 'started again: it is gone, and all else is there', [files(other), v.models()]); v.p.locator('#list .open').nth(1).click(); v.shot('at last')
    i.nothing_outside(before, os.path.realpath(other)); print('       in the folder:', *files(home), sep='\n         ')

def known(p):
    i.port = i.free_port(); os.makedirs(other, exist_ok=True); own = os.path.join(other, SECOND + '.gguf'); os.path.exists(own) or urllib.request.urlretrieve(FROM, own); its = os.path.join(other, SECOND + '.mkp'); before = i.files()
    old = open(os.path.join(old_at, i.archive), 'rb').read(); i.unpack(old, bare=True); os.path.exists(its) and os.remove(its); i.subprocess.run([os.path.join(home, i.NAME), 'pack', its, own], check=True, stdout=i.subprocess.DEVNULL); sums = {f: hashlib.sha256(open(f, 'rb').read()).hexdigest() for f in (own, its)}
    SETTINGS = os.path.join(home, 'settings.txt'); mine = f'# これは私のメモ\nmodel={its}\nport={i.port}\nram=2\nthreads=2\nsearch=off\n'; open(SETTINGS, 'w', encoding='utf-8').write(mine); u = i.updates(trial); r = i.github(u.Releases()); r.has[NEW] = open(os.path.join(new_at, i.archive), 'rb').read(); Q = 'What is the capital of France? Answer in one sentence.'
    with Visit(p.chromium, OLD) as v:
        said = v.ask(Q); v.p.click('#new'); v.ask('Write two sentences about the sea.'); v.p.evaluate('localStorage.setItem("temp", "0.3"); post("/api/rules", {text: "短く答える。"})'); q = v.c.new_page(); q.goto(v.p.url.split('#')[0]); q.wait_for_function('info.version'); q.evaluate('window.before = true'); v.p.bring_to_front(); v.shot('old')
        t = time.time(); v.update(NEW); tell('updated by the button', t); v.shot('updated'); q.bring_to_front()
        try: q.wait_for_function('!window.before', timeout=60000); told = 'has loaded itself anew'
        except Exception: told = q.inner_text('body')[:600]
        check(told.startswith('has') or '読み込み直' in told, 'another page that was open loads itself anew, or says that it must be', told); print('       the other page', told[:200]); q.screenshot(path=os.path.join(pictures, 'other page.png')); q.close()
        check(v.p.evaluate('document.querySelector("#temp").value') == '0.3' and v.p.evaluate('get("/api/rules")')['text'] == '短く答える。', 'what was chosen on the page is kept'); m = [x for x in v.models().values() if x['used']]; check([os.path.realpath(x['where']) for x in m] == [os.path.realpath(its)], 'the model is where it was', m)
        v.p.locator('#list .open').nth(1).click(); v.there(Q); check(said in v.p.inner_text('#msgs'), 'word for word', said); v.ask('And of Italy?')
    with Visit(p.chromium, NEW) as v: check(v.p.locator('#list .open').count() == 2, 'both conversations, also when it is started again'); v.p.locator('#list .open').first.click()
    now = open(SETTINGS, encoding='utf-8').read(); check(all(l in now.splitlines() for l in mine.splitlines()), 'the settings are as they were', now); check({f: hashlib.sha256(open(f, 'rb').read()).hexdigest() for f in sums} == sums, 'the model is untouched'); i.nothing_outside(before, os.path.realpath(other)); print('       asked for', sorted(set(r.hosts)), r.wrong_calls)

if os.path.exists(other): sys.exit(f'{other} is there already')
os.makedirs(i.temporary['TEMP']); i.open_edge()
with i.sync_playwright() as p:
    for f in fresh, known:
        try: f(p)
        except Exception: check(False, f.__name__ + ' broke off', traceback.format_exc())
        [shutil.rmtree(x, ignore_errors=True) for x in (home, i.profile, os.path.join(i.downloads, 'browser'))]
sys.exit(check.bad != 0)
