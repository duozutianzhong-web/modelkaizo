import ctypes, json, os, subprocess, sys, threading, time, traceback, winreg
from playwright.sync_api import sync_playwright
sys.stdout.reconfigure(encoding='utf-8'); home = os.path.expanduser('~'); conf = os.path.join(os.environ['APPDATA'], 'obsidian', 'obsidian.json'); vault = os.path.join(home, 'Documents', '私の 保管庫'); dot = os.path.join(vault, '.obsidian')
def say(*a): print(f'{time.time() - T0:6.1f}', *a, flush=True)
T0 = time.time()
def path_():
    with winreg.OpenKey(winreg.HKEY_CURRENT_USER, 'Environment') as k:
        try: return winreg.QueryValueEx(k, 'Path')[0]
        except OSError: return ''
def step(f):
    print(f'\n### {f.__name__}: {f.__doc__}', flush=True)
    try: f()
    except Exception: print(traceback.format_exc()[-1500:], flush=True)
def put(name, text):
    f = os.path.join(vault, name); os.makedirs(os.path.dirname(f), exist_ok=True); t = os.path.join(os.path.dirname(f), '.mk-tmp'); open(t, 'w', encoding='utf-8', newline='').write(text); os.replace(t, f)
def get(name): return open(os.path.join(vault, name), encoding='utf-8', newline='').read()
def windows_():
    found = set(); u = ctypes.windll.user32
    @ctypes.WINFUNCTYPE(ctypes.c_bool, ctypes.c_void_p, ctypes.c_void_p)
    def one(h, _):
        if u.IsWindowVisible(ctypes.c_void_p(h)): b = ctypes.create_unicode_buffer(80); c = ctypes.create_unicode_buffer(80); u.GetWindowTextW(ctypes.c_void_p(h), b, 80); u.GetClassNameW(ctypes.c_void_p(h), c, 80); found.add((h, c.value, b.value))
        return True
    u.EnumWindows(one, 0); return found
def until(f, most=15):
    t = time.time()
    while time.time() - t < most:
        if f(): return f'{time.time() - t:.2f} s'
        time.sleep(0.02)
    return f'NOT within {most} s'
def cli(*a, flags=0x08000000, exe='Obsidian.com', cwd=home, wait=40):
    before = windows_(); seen = set(); go = [True]
    def look():
        while go[0]: seen.update(windows_() - before); time.sleep(0.005)
    th = threading.Thread(target=look); th.start(); t = time.time()
    try: r = subprocess.run([os.path.join(app_dir, exe), *a], capture_output=True, timeout=wait, cwd=cwd, stdin=subprocess.DEVNULL, creationflags=flags); out = f'exit {r.returncode} out {r.stdout[:700]!r} err {r.stderr[:300]!r}'; txt = r.stdout.decode('utf-8', 'replace')
    except subprocess.TimeoutExpired as e: out = f'TIMEOUT {e.stdout}'; txt = ''
    dt = time.time() - t; go[0] = False; th.join(); say(f'CLI {exe} {a}: {dt:.2f} s, new windows {[x[1:] for x in seen]}, {out}'); print('      | ' + txt[:500].replace('\n', '\n      | ')); return txt
os.makedirs(vault); put('日記/2026-12-26.md', 'きのう\n'); put('買い物.md', '# 買い物\n- [ ] 牛乳\n- [ ] 卵\n'); put('旅行 計画.md', '# 旅行\n京都\n'); put('別.md', 'b\n')
say('PATH before', path_()); subprocess.run([sys.argv[1], '/S'], check=True); app_dir = next((d for d in (os.path.join(os.environ['LOCALAPPDATA'], 'Programs', 'Obsidian'), os.path.join(os.environ['LOCALAPPDATA'], 'Obsidian'), r'C:\Program Files\Obsidian') if os.path.exists(os.path.join(d, 'Obsidian.exe'))), None)
say('installed in', app_dir, [(f, os.path.getsize(os.path.join(app_dir, f))) for f in os.listdir(app_dir) if f.lower().endswith(('.com', '.exe', '.cmd'))]); say('PATH after the installation', path_()); say('config', os.path.exists(conf))
os.makedirs(os.path.dirname(conf), exist_ok=True); json.dump({'vaults': {'0123456789abcdef': {'path': vault, 'ts': int(time.time() * 1000), 'open': True}}}, open(conf, 'w'))
def start(): return subprocess.Popen([os.path.join(app_dir, 'Obsidian.exe'), '--remote-debugging-port=9222'], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
def quit_(): subprocess.run(['taskkill', '/IM', 'Obsidian.exe'], capture_output=True); time.sleep(3); subprocess.run(['taskkill', '/F', '/T', '/IM', 'Obsidian.exe'], capture_output=True); time.sleep(1)
def page_():
    global page
    for _ in range(60):
        try:
            b = p.chromium.connect_over_cdp('http://127.0.0.1:9222')
            for c in b.contexts:
                for q in c.pages:
                    if q.evaluate('!!(window.app && app.workspace && app.workspace.layoutReady)'): page = q; return
            b.close()
        except Exception as e: last = e
        time.sleep(1)
    raise RuntimeError(f'no page: {last}')
js = lambda x: page.evaluate(x)
def open_(n): js(f'app.workspace.openLinkText({json.dumps(n)}, "", false)'); time.sleep(0.3)
shown = lambda: js('app.workspace.activeEditor?.editor?.getValue() ?? null')
with sync_playwright() as p:
    start(); step(page_)
    def about():
        'the app'
        say(js('[navigator.userAgent, document.title]')); say('obsidian.json', open(conf, encoding='utf-8').read()); say('.obsidian', {f: open(os.path.join(dot, f), encoding='utf-8').read()[:900] for f in os.listdir(dot) if f.endswith('.json')})
    step(about)
    def cli_off():
        'the command line as it comes'
        cli('version'); cli('file')
    step(cli_off)
    def replace_open():
        'a note that is open is replaced, by a hidden file that takes its name'
        for n in range(3): open_('買い物'); t = f'# 買い物\n- [x] 牛乳 {n}\n'; put('買い物.md', t); say('open note shows it after', until(lambda: shown() == t))
        put('別.md', 'neu #x\n'); say('a note that is not open: its cache after', until(lambda: js('(async()=>await app.vault.cachedRead(app.vault.getFileByPath("別.md")))()') == 'neu #x\n'))
        put('新しい.md', 'x'); say('a new note is known after', until(lambda: js('!!app.vault.getFileByPath("新しい.md")'))); say('files Obsidian knows', js('app.vault.getFiles().map(f=>f.path)'))
        os.rename(os.path.join(vault, '新しい.md'), os.path.join(vault, '改名.md')); say('renamed: known after', until(lambda: js('!!app.vault.getFileByPath("改名.md") && !app.vault.getFileByPath("新しい.md")')))
        open_('改名'); os.rename(os.path.join(vault, '改名.md'), os.path.join(vault, '改名2.md')); time.sleep(2); say('the open note is renamed outside: open is now', js('app.workspace.getActiveFile()?.path ?? null'))
    step(replace_open)
    def unsaved():
        'text typed in the editor, and the file is replaced before Obsidian has saved it'
        for wait in (0, 0.5, 1.0, 1.9, 3):
            put('旅行 計画.md', '# 旅行\n京都\n終わり\n'); open_('旅行 計画'); time.sleep(2.5); js('(()=>{const e=app.workspace.activeEditor.editor; e.setCursor({line:1,ch:2}); e.focus();})()'); page.keyboard.type('XYZ'); time.sleep(wait); on_disk = get('旅行 計画.md')
            put('旅行 計画.md', on_disk + '足した行\n'); time.sleep(5); say(f'typed, {wait} s, then replaced (typed text was on the disk: {"XYZ" in on_disk}) -> editor {shown()!r} file {get("旅行 計画.md")!r} notices', js('[...document.querySelectorAll(".notice")].map(n=>n.innerText)'))
        put('旅行 計画.md', '# 旅行\n京都\n終わり\n'); time.sleep(3); page.keyboard.type('Q'); t = time.time(); say('typed text reaches the disk after', until(lambda: 'Q' in get('旅行 計画.md')))
    step(unsaved)
    def workspace():
        'which note is open, by workspace.json'
        w = os.path.join(dot, 'workspace.json')
        def active():
            try: j = json.load(open(w, encoding='utf-8'))
            except (OSError, ValueError): return None
            def find(x):
                if isinstance(x, dict):
                    if x.get('id') == j.get('active'): return x.get('state', {}).get('state', {}).get('file')
                    return next((r for v in x.values() if (r := find(v))), None)
                if isinstance(x, list): return next((r for v in x if (r := find(v))), None)
            return find(j)
        for n in ('買い物', '別', '日記/2026-12-26', '旅行 計画'): open_(n); say(n, 'is in workspace.json after', until(lambda: active() == n + '.md'))
        js('app.workspace.getLeaf("tab").openFile(app.vault.getFileByPath("別.md"))'); say('in a new tab after', until(lambda: active() == '別.md')); say(open(w, encoding='utf-8').read()[:2500])
    step(workspace)
    def plugins():
        'daily notes and trash as Obsidian writes them'
        say('daily by default', js('[app.internalPlugins.getPluginById("daily-notes").enabled, app.internalPlugins.getPluginById("daily-notes").instance.options]')); say('trash by default', js('[app.vault.getConfig("trashOption"), app.vault.getConfig("newFileLocation"), app.vault.getConfig("useMarkdownLinks"), app.vault.getConfig("alwaysUpdateLinks"), app.vault.getConfig("attachmentFolderPath")]'))
        js('app.commands.executeCommandById("daily-notes")'); time.sleep(2); say('today\'s note is', js('app.workspace.getActiveFile()?.path'), 'daily-notes.json there:', os.path.exists(os.path.join(dot, 'daily-notes.json')))
        js('(async()=>{app.setting.open(); app.setting.openTabById("daily-notes")})()'); time.sleep(1); say(js('document.querySelector(".vertical-tab-content")?.innerText')); boxes = page.locator('.vertical-tab-content input[type=text], .vertical-tab-content input[type=search]'); say('fields', boxes.count())
        for i, x in enumerate(('YYYY/MM/YYYY-MM-DD ddd', '日記', '型/日')):
            if i < boxes.count(): boxes.nth(i).fill(x); time.sleep(0.5)
        js('app.setting.close()'); time.sleep(3); f = os.path.join(dot, 'daily-notes.json'); say('daily-notes.json', open(f, encoding='utf-8').read() if os.path.exists(f) else None); js('app.commands.executeCommandById("daily-notes")'); time.sleep(2); say('today\'s note is', js('app.workspace.getActiveFile()?.path'), 'language', js('[window.moment.locale(), localStorage.language]'))
        for t in ('local', 'none', 'system'): js(f'app.vault.setConfig("trashOption", "{t}")'); time.sleep(3); say(t, 'app.json', open(os.path.join(dot, 'app.json'), encoding='utf-8').read())
        js('app.vault.setConfig("trashOption", "local")'); js('(async()=>{await app.fileManager.trashFile(app.vault.getFileByPath("日記/2026-12-26.md"))})()'); time.sleep(2); say('.trash has', [os.path.join(a, x)[len(vault):] for a, _, b in os.walk(os.path.join(vault, '.trash')) for x in b])
        put('日記/2026-12-26.md', 'x'); time.sleep(1); js('(async()=>{await app.fileManager.trashFile(app.vault.getFileByPath("日記/2026-12-26.md"))})()'); time.sleep(2); say('the same name again:', [os.path.join(a, x)[len(vault):] for a, _, b in os.walk(os.path.join(vault, '.trash')) for x in b])
    step(plugins)
    def switch_on():
        'the command line switched on in the settings, as a person does it'
        js('(()=>{app.setting.open(); app.setting.openTabById("about")})()'); time.sleep(1); item = page.locator('.setting-item', has_text='Command line interface').first; say('setting', item.inner_text()); item.locator('.checkbox-container').first.click(); time.sleep(2); say('asks', js('[...document.querySelectorAll(".modal")].map(m=>m.innerText.slice(0,600))'))
        for b in page.locator('.modal button').all():
            if b.is_visible() and any(w in b.inner_text() for w in ('Register', 'register')): say('presses', b.inner_text()); b.click(); time.sleep(3); break
        say('obsidian.json', open(conf, encoding='utf-8').read()); say('PATH', path_()); say('modals', js('[...document.querySelectorAll(".modal,.notice")].map(m=>m.innerText.slice(0,300))')); page.keyboard.press('Escape'); page.keyboard.press('Escape'); js('app.setting.close()')
    step(switch_on)
    def cli_on():
        'the command line'
        open_('買い物'); cli('version'); cli('file'); cli('file'); cli('file', flags=0); cli('file', flags=0x8); cli('vault'); cli('vault=私の 保管庫', 'file'); cli('vault=nothing', 'file'); cli('tabs'); cli('recents'); cli('daily:path'); cli('nonsense'); cli('eval', 'code=app.workspace.getActiveFile()?.path'); cli('file', exe='Obsidian.exe'); open_('旅行 計画'); cli('file')
        for l in ('graph',): js('app.commands.executeCommandById("graph:open")'); time.sleep(1); cli('file')
    step(cli_on)
    def cli_closed():
        'the command line while Obsidian is closed'
        quit_(); cli('file', wait=30); say('running now', subprocess.run(['tasklist', '/FI', 'IMAGENAME eq Obsidian.exe'], capture_output=True, text=True).stdout[-300:]); say('windows', [x[1:] for x in windows_()]); say('obsidian.json', open(conf, encoding='utf-8').read()); quit_()
    step(cli_closed)
    def by_file():
        'switched on by "cli": true in obsidian.json only'
        j = json.load(open(conf, encoding='utf-8')); say(j)
        if 'cli' in j: j['cli'] = False; json.dump(j, open(conf, 'w')); start(); page_(); cli('version'); quit_()
    step(by_file)
