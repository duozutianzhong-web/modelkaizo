# What a person does with the archive of a release: install.py FOLDER_OF_THE_ARCHIVES VERSION [TRIAL [TRIAL_BEFORE] | NEXT [FOLDER_OF_ITS_ARCHIVES TRIAL]]. Needs numpy, gguf and playwright.
# Unpacks it in the downloads, opens start.bat or start.sh, chats in a real browser, closes the window, and does it again: the conversation
# is still there. Then the same with TRIAL, the program that `modelkaizo_trial` makes, in place of the one in the archive: a click on the page
# changes the version before the newest of web/changes.json, made from TRIAL_BEFORE if given, for the newest. Or with the published program itself, to which GitHub offers the version NEXT;
# with FOLDER_OF_ITS_ARCHIVES that one is not published yet, and a stand-in for GitHub offers it, after a broken one (made from TRIAL) that the old version has to undo. Nothing may lie outside the
# program's folder but the key in the profile and the list of folders used. VERSION: what the program in the archive has to say it is.
# It uses the real profile of whoever runs it, so it is meant for a computer that is thrown away, or for a HOME of its own.
import ast, collections, concurrent.futures, faulthandler, hashlib, io, json, os, re, shutil, socket, ssl, subprocess, sys, tarfile, tempfile, threading, time, types, urllib.parse, zipfile
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')); from tools import CHATS, Checks, free_port, make, odd, tree
from window import plain, window
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..', 'tools')); import release_notes
from playwright.sync_api import sync_playwright
class Steps(Checks):  # no step may last longer than 3 minutes: what hangs ends the test, and is named. Only the disk may take its time
    def __init__(s): super().__init__(); s.timer = None; s.now('the start')
    def now(s, what, most=180):
        if s.timer: s.timer.cancel()
        s.timer = threading.Timer(most, s.hangs, [what]); s.timer.daemon = True; s.timer.start()
    def __call__(s, ok, what, detail=''): super().__call__(ok, what, detail); s.now('what comes after: ' + what); return ok
    def hangs(s, what): super().__call__(False, 'it hangs', what); faulthandler.dump_traceback(); os._exit(1)
windows = os.name == 'nt'; check = Steps(); os.environ['NO_PROXY'] = os.environ['no_proxy'] = 'localhost,127.0.0.1'; archives = os.path.abspath(sys.argv[1]); archive = 'modelkaizo-windows.zip' if windows else 'modelkaizo-linux.tar.gz'; NAME = 'modelkaizo' + '.exe' * windows; START = 'start.bat' if windows else 'start.sh'
sys.stdout.reconfigure(encoding='utf-8'); user = os.path.expanduser('~'); profile = os.path.join(os.environ['LOCALAPPDATA'] if windows else os.path.join(user, '.config'), 'modelkaizo')
downloads = os.path.join(user, 'Downloads', '新しい フォルダー'); home = os.path.join(downloads, 'modelkaizo'); port = free_port(); MARK = '[ZoneTransfer]\nZoneId=3\n'
KERNEL = sys.argv[2] == '0.0.1' or [int(x) for x in re.findall(r'\d+', sys.argv[2])] >= [1, 3]  # there is one in the program since 1.3.0, and its licence beside it; 0.0.1: just built
ANSWER = 'はい、どうぞ。\n'; GOAL = '鯨の好物'
SCRIPT = json.dumps({'</think>': ANSWER, ANSWER: '<|im_end|>', '\n': GOAL, GOAL: '</parameter>\n<parameter=queries>\n鯨 好物\n</parameter>', '<think>': '</think>', '=': 'one more'})  # what it answers, and what it would search for; as in notes.py

# Obsidian's list, and a vault of it where OneDrive puts the documents. They are there before anything is started, so that a change in them is one outside the program's folder.
NAME_OF_VAULT = 'Vault'; vault = os.path.join(user, 'OneDrive', 'Documents', NAME_OF_VAULT); lists = os.path.join(os.environ['APPDATA'] if windows else os.path.join(user, '.config'), 'obsidian')
def put(text, *path): os.makedirs(os.path.dirname(os.path.join(*path)), exist_ok=True); open(os.path.join(*path), 'x', encoding='utf-8').write(text)

# Where a program could leave something. What Windows and the browser write all the time counts as theirs, unless it has our name.
# MpSigStub.log is Defender's, when it gets its new signatures, and USO... are the folders of Windows Update. Firefox has a task of its own that runs in the background. Edge has a folder of its own for temporary files, so that what lies in the usual one is ours.
places = [user, *({os.environ[k] for k in ('ProgramData', 'PUBLIC', 'TEMP')} | {os.path.join(os.environ['SystemRoot'], 'Temp')} if windows else [tempfile.gettempdir()])]; theirs = re.compile(r'\\(AppData\\Local|AppData\\Roaming|AppData\\LocalLow|ProgramData)\\(Microsoft|Packages)\\|\\ntuser\.dat|\\Windows\\Temp\\MpSigStub\.log$|\\Windows\\Temp\\[0-9A-F]{8}(-[0-9A-F]{4}){3}-[0-9A-F]{12}[^\\]*\\|\\ProgramData\\USO(Private|Shared)\\|\\ProgramData\\regid\.1991-06\.com\.microsoft\\|\\AppData\\Local\\D3DSCache\\|\\(AppData\\Local|AppData\\Roaming|ProgramData)\\Mozilla' if windows else '^$', re.I)
temporary = {**os.environ, 'TEMP': os.path.join(downloads, 'temp'), 'TMP': os.path.join(downloads, 'temp')}
def files():  # with their size and time of writing, and the empty folders. As the folders tell it: on GitHub's machines it takes many minutes to open each of the 40000 files for it
    def look(folder):  # what is in it, and the folders to look at next
        found = {}; more = []
        try: inside = list(os.scandir(folder))
        except OSError: return found, more  # gone meanwhile, or closed to us
        if not inside: found[folder] = None
        for e in inside:
            try:
                if not e.is_dir(follow_symlinks=False) or e.is_junction(): s = e.stat(follow_symlinks=False); found[e.path] = s.st_size, s.st_mtime_ns
                elif e.path != downloads: more.append(e.path)
            except OSError: pass
        return found, more
    found = {}; start = time.time(); todo = list({os.path.realpath(p) for p in places})
    with concurrent.futures.ThreadPoolExecutor(32) as several:  # still, the disk of a new machine takes up to three minutes
        while todo:
            seen = list(several.map(look, todo)); todo = [f for _, more in seen for f in more]
            for part, _ in seen: found.update(part)
    most = collections.Counter(os.sep.join(f.split(os.sep)[:5]) for f in found).most_common(6)
    print(f'       {len(found)} files listed in {time.time() - start:.1f} s, most of them in', *(f'{f} ({n})' for f, n in most), flush=True); return found
def about(file):  # how large it is and how it begins
    try: b = open(file, 'rb').read(); return f'{file}  {len(b)} bytes: {b[:60]!r}'
    except OSError as e: return f'{file}  {e}'

def with_program(data):  # the archive with another program in it
    b = io.BytesIO(); name = 'modelkaizo/' + NAME; whole = os.path.join(archives, archive)
    if windows:
        with zipfile.ZipFile(whole) as old, zipfile.ZipFile(b, 'w') as new:
            for i in old.infolist(): new.writestr(i, data if i.filename == name else old.read(i))
    else:
        with tarfile.open(whole) as old, tarfile.open(fileobj=b, mode='w:gz', compresslevel=1) as new:
            for i in old: d = data if i.name == name else old.extractfile(i).read() if i.isfile() else b''; i.size = len(d); new.addfile(i, io.BytesIO(d))
    return b.getvalue()
def marked(name): return os.path.exists(os.path.join(home, name) + ':Zone.Identifier')
def unpack(data, bare=False):  # bare: without a model and settings
    file = os.path.join(downloads, archive); open(file, 'wb').write(data)
    if windows:
        open(file + ':Zone.Identifier', 'w').write(MARK)  # as a browser leaves it
        subprocess.run(['powershell', '-NoProfile', '-Command', '$s = New-Object -ComObject Shell.Application; $s.NameSpace($env:TO).CopyHere($s.NameSpace($env:ZIP).Items(), 0x614)'], env={**os.environ, 'TO': downloads, 'ZIP': file}, check=True, timeout=120)  # Explorer's own way, without its windows
        check(marked(START) and marked(NAME), 'Explorer hands the mark of the internet on to the files')
    else: tarfile.open(file).extractall(downloads, filter='tar')
    inside = sorted(os.listdir(home)); check(inside == sorted(['THIRD_PARTY.md', 'はじめかた.txt', NAME, START] + ['GPL-2.0.txt'] * KERNEL + ['LGPL-2.1.txt'] * (not windows)), 'unpacked', inside); guide = open(os.path.join(home, 'はじめかた.txt'), 'rb').read(); check(guide.count(b'\r\n') == guide.count(b'\n') * windows, 'the guide has the line ends of this system')
    if bare: return
    models = os.path.join(home, 'models'); os.mkdir(models); make(os.path.join(home, NAME), models, 'tiny', 'qwen4exp', SCRIPT)
    open(os.path.join(home, 'settings.txt'), 'w', encoding='utf-8').write(f'model={os.path.join("models", "tiny.mkp")}\nport={port}\nram=1\nsearch=off\n')

def open_edge():  # the browser of this person is open already; the program's page goes there
    if windows: subprocess.run(['cmd', '/c', 'start', 'msedge', 'about:blank'], env=temporary, check=True, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
class Visit:  # of the page, from the opening of start.bat to the closing of its window. Windows begins with its Japanese code page, with which the start.bat of 1.1.0 could not be opened
    def __init__(s, browser, version):
        file = os.path.join(home, START); s.end, text, ok = window(f'cmd /c "chcp {437 if version == "1.1.0" else 932} > nul & cmd /c ""{file}"""' if windows else [file], ['終わるときは、この窓を閉じてください。']); s.c = None; s.text = text
        link = re.search(rf'http://127\.0\.0\.1:{port}/#code=\w+', text); check(ok and link and '入力してEnter' not in plain(text).split('準備ができました')[0] and plain(f'modelkaizo {version}') in plain(text), f'{START} starts {version} without a question', text)
        try:
            s.c = browser.launch_persistent_context(os.path.join(downloads, 'browser'), channel='msedge' if windows else None, env=temporary); s.p = s.c.new_page(); s.wrong = []; s.p.on('pageerror', lambda e: s.wrong.append(e.message)); s.p.set_default_timeout(60000); s.p.goto(link[0])
        except BaseException: s.__exit__(True); raise
    def __enter__(s): return s
    def ask(s, question):
        n = s.p.locator('.bot').count(); s.p.select_option('#effort', 'off'); s.p.fill('#text', question); s.p.click('#go'); s.p.wait_for_function('n => document.querySelectorAll(".bot").length > n && !document.body.classList.contains("busy")', arg=n)
        said = s.p.locator('.bot .body').last.inner_text(); check(said.strip() == ANSWER.strip() and not s.wrong, f'the page answers {question}', f'{said} {s.wrong}')
    def there(s, *questions):  # the conversation that is open
        s.p.wait_for_function('n => document.querySelectorAll(".bot .body").length == n', arg=len(questions)); seen = s.p.inner_text('#msgs'); check(all(q in seen for q in questions) and seen.count(ANSWER.strip()) == len(questions), 'the conversation is still there', seen)
    def settings(s):  # where the vault is chosen: since 1.2.0 in a part of its own
        s.p.click('#set'); part = s.p.locator('#parts [data-part=notes]')
        if part.count() and not s.p.is_visible('#vault'): part.click()
        for _ in range(20):  # up to 1.3.13 the list stayed away if the settings were opened before the program had told the page of itself
            if s.p.is_visible('#vault'): break
            s.p.wait_for_timeout(500); s.p.click('#shut'); s.p.click('#set'); part.click() if part.count() and not s.p.is_visible('#vault') else None
    def choose(s, name):  # a vault in the settings
        s.settings(); s.p.select_option('#vault', label=name); s.p.locator('#vaultsay', has_text='Obsidianは使いません' if name == '使わない' else f'「{name}」').wait_for(); s.p.click('#shut')
    def noted(s):  # the last answer has the note, and its number opens it in Obsidian
        to = [urllib.parse.unquote(a.get_attribute('href')) for a in s.p.locator('.bot').last.locator('a[href^="obsidian:"]').all()]; check(to and set(to) == {f'obsidian://open?vault={NAME_OF_VAULT}&file=生き物/鯨'}, 'answered from the note, with a link that opens it', to)
    def update(s, version):  # by the button of the page, which then comes back by itself
        s.p.evaluate('window.before = true'); s.p.click('#update .yes >> text=更新する'); s.p.locator('#update h2', has_text=f'更新しました({version})').wait_for(); check(s.p.evaluate('!window.before'), f'a click changes it for {version}, and the page comes back', s.p.inner_text('body'))
    def kill(s): s.c.close(); s.c = None; s.end()
    def __exit__(s, kind, e=None, _=None):
        if kind and s.c: check(False, 'the visit', f'{e}\n{s.p.inner_text("body")}')
        if s.c: s.c.close()
        elif not kind: return  # killed
        if kind: s.end(); return
        s.end(close=True)
        for _ in range(100):  # the program is gone a moment before the system has taken back its memory, and after that its port
            with socket.socket() as x:
                if x.connect_ex(('127.0.0.1', port)): break
            time.sleep(0.1)
        left = subprocess.run(['tasklist', '/FI', f'IMAGENAME eq {NAME}'] if windows else ['pgrep', '-af', home], capture_output=True, encoding='utf-8', errors='replace').stdout
        with socket.socket() as x: check('modelkaizo.exe' not in left and (windows or not left) and x.connect_ex(('127.0.0.1', port)), 'closing the window ends the program', left)
def of_windows(f):  # made by a service of Windows, which the program is not: it belongs to SYSTEM, LOCAL SERVICE, NETWORK SERVICE or one with an own number
    if not windows: return False
    r = subprocess.run(['powershell', '-NoProfile', '-Command', '(Get-Acl -LiteralPath $env:OF).GetOwner([System.Security.Principal.SecurityIdentifier]).Value'], env={**os.environ, 'OF': f}, capture_output=True, text=True).stdout.strip(); return bool(re.fullmatch(r'S-1-5-(18|19|20|80-[\d-]+)', r))
def nothing_outside(before, his=os.path.join(os.path.realpath(vault), 'modelkaizo')):  # his: a folder in which something may be new
    new = sorted(f for f, s in files().items() if before.get(f, 0) != s and not f.startswith(his + os.sep)); ours = [f for f in new if 'modelkaizo' in f.lower() or not theirs.search(f) and (f.startswith(profile) or not of_windows(f))]; print(f'new or changed outside the folder of the program, besides {len(new) - len(ours)} files of Windows and its browser:', *ours, sep='\n  ')
    check(ours == [os.path.join(profile, f) for f in ('folders.json', 'secret')], 'nothing outside the folder but the key in the profile, which folder it was, and the notes in their own folder of the vault', '\n'.join(about(f) for f in ours if not f.startswith(profile)))
    left = odd(tree(home), ['THIRD_PARTY.md', 'GPL-2.0.txt', 'LGPL-2.1.txt', 'はじめかた.txt', re.escape(NAME), re.escape(START), 'settings.txt', r'models/tiny\.(gguf|mkp)', rf'updates/(settings|ready|previous-{re.escape(NAME)})', *('(models/)?chats/' + c for c in CHATS)]); check(not left, 'nothing inside the folder but what belongs there', left)
class Web:  # in place of the service that searches: it counts who comes, and hangs up
    def __init__(s): s.asked = 0; s.at = socket.create_server(('127.0.0.1', 0)); s.port = s.at.getsockname()[1]; threading.Thread(target=s.hear, daemon=True).start()
    def hear(s):
        while True:
            try: c, _ = s.at.accept(); s.asked += 1; c.close()
            except OSError: return
    def __enter__(s): return s
    def __exit__(s, *_): s.at.close()
def github(r):  # our releases r as GitHub's, for a program that asks GitHub and nobody else: curl goes through this proxy, and trusts this certificate
    d = tempfile.mkdtemp(dir=downloads); key, cert = (os.path.join(d, f) for f in ('key.pem', 'cert.pem'))
    subprocess.run(['openssl', 'req', '-x509', '-newkey', 'rsa:2048', '-nodes', '-days', '2', '-keyout', 'key.pem', '-out', 'cert.pem', '-subj', '/CN=stand-in', '-addext', 'subjectAltName=DNS:api.github.com,DNS:github.com'], cwd=d, check=True, capture_output=True)
    tls = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); tls.load_cert_chain(cert, key); at = socket.create_server(('127.0.0.1', 0)); plain_list = r.list; REPO = '/duozutianzhong-web/modelkaizo/releases'
    if windows: subprocess.run(['certutil', '-addstore', 'Root', 'cert.pem'], cwd=d, check=True, capture_output=True)
    shutil.copy(cert, os.path.join(d, 'trusted.pem')); os.remove(key); os.environ.update(HTTPS_PROXY=f'http://127.0.0.1:{at.getsockname()[1]}', https_proxy=f'http://127.0.0.1:{at.getsockname()[1]}', CURL_CA_BUNDLE=os.path.join(d, 'trusted.pem'))
    r.list = lambda: [{**x, 'body': release_notes.notes(x['tag_name'], [{**n, 'date': n['date'] or '2027-01-01'} for n in newest])} if x['tag_name'][1:] in [n['version'] for n in newest] else x for x in plain_list()]
    class Ask(type(r).Ask):
        def do_GET(s): s.path = {'api.github.com/repos' + REPO + '?per_page=30': '/releases'}.get(s.host + s.path, s.path.replace(REPO + '/download/', '/download/') if s.host == 'github.com' else '/'); super().do_GET()
    def serve(c, a):
        try:
            head = b''
            while not head.endswith(b'\r\n\r\n'): head += c.recv(1) or b'\r\n\r\n'
            to = head.split()[1:2]; host = to[0].decode().removesuffix(':443') if to else ''; r.hosts.append(host)
            if host not in ('api.github.com', 'github.com'): return
            c.sendall(b'HTTP/1.1 200 OK\r\n\r\n'); c = tls.wrap_socket(c, server_side=True); type('Ask', (Ask,), {'host': host})(c, a, r)
        except OSError as e: r.wrong_calls.append(repr(e))
        finally: c.close()
    def hear():
        while True: threading.Thread(target=serve, args=at.accept(), daemon=True).start()
    r.hosts = []; r.wrong_calls = []; threading.Thread(target=hear, daemon=True).start(); return r
def updates(trial):  # what update.py has: programs of any version, and a place where releases lie. It is a program itself; what it does begins with the first `with`
    m = types.ModuleType('update'); m.__file__ = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'update.py'); all = ast.parse(open(m.__file__, encoding='utf-8').read()); all.body = all.body[:next(i for i, x in enumerate(all.body) if isinstance(x, ast.With))]
    given = sys.argv; sys.argv = ['update.py', trial]; exec(compile(all, m.__file__, 'exec'), m.__dict__); sys.argv = given; return m

sums = dict(reversed(l.split(maxsplit=1)) for l in open(os.path.join(archives, 'SHA256SUMS.txt'), encoding='utf-8').read().splitlines()); whole = open(os.path.join(archives, archive), 'rb').read()
check(sums.get(archive, sums.get('*' + archive)) == hashlib.sha256(whole).hexdigest(), 'the checksum is right', sums); more = ''.join(sys.argv[3:4]); newest = release_notes.read(); NEXT = more if re.fullmatch(r'[\d.]+', more) else newest[0]['version']
for f in (downloads, profile, vault, lists):
    if os.path.exists(f): sys.exit(f'{f} is there already')
put(json.dumps({'vaults': {'x': {'path': vault, 'ts': 1}}}), lists, 'obsidian.json'); put('# 鯨\n鯨の好物はイカ。\n', vault, '生き物', '鯨.md'); put('鯨の設定', vault, '.obsidian', 'x.md')
os.makedirs(temporary['TEMP'])
check.now('Edge opens')
open_edge()
check.now('playwright starts')
with sync_playwright() as p:
    check.now('the list of all files', 600); before = files(); check.now('the archive is unpacked'); unpack(whole)
    with Visit(p.chromium, sys.argv[2]) as v: v.ask('最初の質問')
    with Visit(p.chromium, sys.argv[2]) as v: v.p.click('#list .open'); v.there('最初の質問'); v.ask('次の質問'); v.kill()
    with Visit(p.chromium, sys.argv[2]) as v: v.p.click('#list .open'); v.there('最初の質問', '次の質問')  # after it was killed
    with Web() as web:
        f = os.path.join(home, 'settings.txt'); was = open(f, encoding='utf-8').read(); open(f, 'w', encoding='utf-8').write(was.replace('search=off', f'search=https://localhost:{web.port}/mcp'))
        with Visit(p.chromium, sys.argv[2]) as v:
            v.choose(NAME_OF_VAULT); v.p.check('#usenotes'); v.ask('鯨の好物は？'); v.noted(); check(not web.asked, 'the web hears nothing of a question that a note answers', web.asked)
            if [int(x) for x in re.findall(r'\d+', sys.argv[2])] >= [1, 1, 2]: v.ask('ネットでも調べて'); check(web.asked and v.p.locator('.bot').count() == 2 and not v.wrong, 'but is asked about the next one all the same', [web.asked, v.wrong, v.p.inner_text('#msgs')])  # before 1.1.2 a note closed the web
        open(f, 'w', encoding='utf-8').write(was)
    with Visit(p.chromium, sys.argv[2]) as v:
        v.settings(); v.p.wait_for_function('n => document.querySelector("#vault").selectedOptions[0]?.text == n', arg=NAME_OF_VAULT); check(v.p.is_checked('#usenotes'), 'the notes are still chosen'); v.p.click('#shut'); v.ask('鯨の好物は何だった？'); v.noted()
        index = lambda: [f for f in tree(home) if '.notes' in f]; check(index(), 'there is an index'); v.choose('使わない'); left = [f for f in index() if '/.notes-undo/' not in f]; check(not left, 'switched off, nothing is left of it but what a change of a note can be taken back with, for 30 days', left)
    nothing_outside(before); [shutil.rmtree(f) for f in (home, profile, os.path.join(downloads, 'browser'))]  # as the guide says to who wants to be rid of it

    if not more: sys.exit(check.bad != 0)
    SETTINGS = os.path.join(home, 'settings.txt')
    if sys.argv[4:] and more == NEXT:  # the new one is not published yet
        BAD = '99.0.0'; old = sys.argv[2]; u = updates(sys.argv[5]); r = github(u.Releases()); r.has[BAD] = with_program(u.program(BAD, does='ends')); unpack(whole); mine = open(SETTINGS, encoding='utf-8').read().replace('ram=1\n', '') + '# これは私のメモ\n'; open(SETTINGS, 'w', encoding='utf-8').write(mine)
        with Visit(p.chromium, old) as v:
            check('最大で約5.0GB' in plain(v.text), 'it uses at most 5 GB', v.text); mine = open(SETTINGS, 'rb').read(); v.ask('まえの質問'); v.p.click('#update .yes >> text=更新する'); v.p.locator('#update', has_text='前の版に戻しました').wait_for(); check(BAD in v.p.inner_text('#update'), f'one that does not start is undone, and {old} says so', v.p.inner_text('#update')); v.there('まえの質問'); v.ask('そのあと')
        del r.has[BAD]; r.has[NEXT] = open(os.path.join(sys.argv[4], archive), 'rb').read(); print('       asked for', r.hosts, r.wrong_calls)
    elif more == NEXT: old = sys.argv[2]; unpack(whole)
    else: old = newest[1]['version']; u = updates(more); was = updates(sys.argv[-1]); r = u.Releases(); r.has[NEXT] = with_program(u.program(NEXT, **{'from': r.at})); unpack(with_program(was.program(old, **{'from': r.at})))
    with Visit(p.chromium, old) as v: v.ask('最初の質問'); v.update(NEXT); told = v.p.inner_text('#update'); check(NEXT != newest[0]['version'] or all(c in told for c in newest[0]['changes']), 'and tells what is new', told); v.there('最初の質問'); v.ask('次の質問')
    with Visit(p.chromium, NEXT) as v: check(more != NEXT or not sys.argv[4:] or '最大で約5.0GB' in plain(v.text) and open(SETTINGS, 'rb').read() == mine, 'the settings are as they were', v.text); v.p.click('#list .open'); v.there('最初の質問', '次の質問'); v.ask('もう1つ')
    if windows and old == '1.1.0': check(open(os.path.join(home, START), 'rb').read() == open(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..', START), 'rb').read() and marked(START), 'the start.bat of 1.1.0 has been changed for the new one')
    # `ready`, where the program says its port, stays when its window is closed; the next start takes it away
    left = set(os.listdir(os.path.join(home, 'updates'))); check(left - {'ready'} == {'previous-' + NAME, 'settings'} and (not windows or marked(NAME)), 'only the version before is left, and the new one has the mark of the old one', left); nothing_outside(before)
sys.exit(check.bad != 0)
