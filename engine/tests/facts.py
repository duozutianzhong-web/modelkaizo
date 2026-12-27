import ctypes, json, os, re, subprocess, sys, threading, time, traceback, winreg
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
    def same_line():
        'typed in the very line that is replaced, not saved yet; and twice in a row'
        for name, old, new in (('the same line', '京都', '奈良'), ('the line taken out', '京都\n', '')):
            put('旅行 計画.md', '# 旅行\n京都\n終わり\n'); open_('旅行 計画'); time.sleep(2.5); js('(()=>{const e=app.workspace.activeEditor.editor; e.setCursor({line:1,ch:2}); e.focus();})()'); page.keyboard.type('XYZ'); put('旅行 計画.md', get('旅行 計画.md').replace(old, new)); time.sleep(5); say(f'{name}: editor {shown()!r} file {get("旅行 計画.md")!r}')
        put('旅行 計画.md', 'a\n'); put('旅行 計画.md', 'b\n'); time.sleep(2); say('twice at once: editor', repr(shown())); os.remove(os.path.join(vault, '旅行 計画.md')); time.sleep(2); say('the open note is gone: active', js('app.workspace.getActiveFile()?.path ?? null'), 'file back?', os.path.exists(os.path.join(vault, '旅行 計画.md'))); put('旅行 計画.md', 'c\n')
    step(same_line)
    def daily():
        'daily-notes.json'
        js('(async()=>{const q=app.internalPlugins.getPluginById("daily-notes"); Object.assign(q.instance.options,{format:"YYYY/MM/YYYY-MM-DD ddd",folder:"日記",template:"型/日"}); await q.saveData(q.instance.options)})()'); time.sleep(2); say(open(os.path.join(dot, 'daily-notes.json'), encoding='utf-8').read()); put('型/日.md', '# {{title}}\n{{date}} {{time}} {{date:YYYY年M月D日(ddd)}}\n'); time.sleep(1); js('app.commands.executeCommandById("daily-notes")'); time.sleep(3); say(js('app.workspace.getActiveFile()?.path'), repr(shown())); say('core-plugins.json', os.path.exists(os.path.join(dot, 'core-plugins.json')) and open(os.path.join(dot, 'core-plugins.json')).read()[:400])
    step(daily)
    def switch_on():
        'the command line switched on in the settings'
        js('(()=>{app.setting.open(); app.setting.openTabById("about")})()'); time.sleep(2)
        pages = [q for c in page.context.browser.contexts for q in c.pages]; say('pages', [(q.url[:60], q.title()) for q in pages], js('app.setting.settingTabs.map(t=>t.id+"="+t.name)'))
        for q in pages:
            say('text', q.evaluate('document.querySelector(".vertical-tab-content-container")?.innerText?.slice(0,3000) ?? null')); items = q.locator('.setting-item', has_text=re.compile('command line', re.I))
            if not items.count(): continue
            items.first.locator('.checkbox-container').click(); time.sleep(2); say('asks', q.evaluate('[...document.querySelectorAll(".modal")].map(m=>m.innerText.slice(-500))'))
            for b in q.locator('button').all():
                if b.is_visible() and 'egister' in b.inner_text(): say('presses', b.inner_text()); b.click(); time.sleep(3); break
            break
        say('obsidian.json', open(conf, encoding='utf-8').read()); say('PATH', path_()); js('app.setting.close()')
        if '"cli":true' not in open(conf, encoding='utf-8').read(): quit_(); c = json.load(open(conf, encoding='utf-8')); c['cli'] = True; json.dump(c, open(conf, 'w')); start(); page_(); say('switched on by the file instead', open(conf).read())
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
