# What a person does with the archive of a release: install.py FOLDER_OF_THE_ARCHIVES. Needs numpy, gguf and playwright.
# Unpacks it in the downloads, opens start.bat or start.sh, chats in a real browser, closes the window, and does it again: the conversation
# is still there. At the end nothing may lie outside the program's folder but the two keys in the profile. It uses the real profile of whoever
# runs it, so it is meant for a computer that is thrown away, or for a HOME of its own.
import hashlib, json, os, re, shutil, socket, subprocess, sys, tarfile, tempfile
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')); from tools import Checks, free_port, make
from window import plain, window
from playwright.sync_api import sync_playwright
windows = os.name == 'nt'; check = Checks(); archives = os.path.abspath(sys.argv[1]); archive = 'modelkaizo-windows.zip' if windows else 'modelkaizo-linux.tar.gz'
sys.stdout.reconfigure(encoding='utf-8'); user = os.path.expanduser('~'); profile = os.path.join(os.environ['LOCALAPPDATA'] if windows else os.path.join(user, '.config'), 'modelkaizo')
downloads = os.path.join(user, 'Downloads', '新しい フォルダー'); home = os.path.join(downloads, 'modelkaizo'); port = free_port(); MARK = '[ZoneTransfer]\nZoneId=3\n'
ANSWER = 'はい、どうぞ。\n'; SCRIPT = json.dumps({'</think>': ANSWER, ANSWER: '<|im_end|>'})

# Where a program could leave something. What Windows and the browser write all the time counts as theirs, unless it has our name.
# Edge has a folder of its own for temporary files, so that what lies in the usual one is ours.
places = [user, *({os.environ[k] for k in ('ProgramData', 'PUBLIC', 'TEMP')} | {os.path.join(os.environ['SystemRoot'], 'Temp')} if windows else [tempfile.gettempdir()])]; theirs = re.compile(r'\\(AppData\\Local|AppData\\Roaming|AppData\\LocalLow|ProgramData)\\(Microsoft|Packages)\\|\\ntuser\.dat' if windows else '^$', re.I)
def files():  # with their size and time of writing, and the empty folders
    found = {}
    for place in {os.path.realpath(p) for p in places}:
        for folder, inside, names in os.walk(place):
            if folder == downloads: inside.clear(); continue
            if not inside and not names: found[folder] = None
            for n in names:
                try: s = os.lstat(p := os.path.join(folder, n)); found[p] = s.st_size, s.st_mtime_ns
                except OSError: pass  # gone meanwhile
    return found
def about(file):  # how large it is and how it begins
    try: b = open(file, 'rb').read(); return f'{file}  {len(b)} bytes: {b[:60]!r}'
    except OSError as e: return f'{file}  {e}'
def marked(name): return os.path.exists(os.path.join(home, name) + ':Zone.Identifier')
def unpack():
    file = os.path.join(downloads, archive); shutil.copy(os.path.join(archives, archive), file)
    if not windows: tarfile.open(file).extractall(downloads, filter='tar'); return
    open(file + ':Zone.Identifier', 'w').write(MARK)  # as a browser leaves it
    subprocess.run(['powershell', '-NoProfile', '-Command', '$s = New-Object -ComObject Shell.Application; $s.NameSpace($env:TO).CopyHere($s.NameSpace($env:ZIP).Items(), 0x614)'], env={**os.environ, 'TO': downloads, 'ZIP': file}, check=True, timeout=120)  # Explorer's own way, without its windows
    by_explorer = marked('start.bat') and marked('modelkaizo.exe'); print('the mark of the internet was put on the files by', 'Explorer' if by_explorer else 'this test')
    if not by_explorer:
        for n in os.listdir(home): open(os.path.join(home, n) + ':Zone.Identifier', 'w').write(MARK)

def start(what):  # returns what ends it and the address to open
    file = os.path.join(home, 'start.bat' if windows else 'start.sh'); end, text, ok = window(f'cmd /c ""{file}""' if windows else [file], ['終わるときは、この窓を閉じてください。'])
    link = re.search(rf'http://127\.0\.0\.1:{port}/#code=\w+', text); check(ok and link and '入力してEnter' not in plain(text).split('準備ができました')[0], what + ' without a question', text); return end, link and link[0]
def stop(end):
    end(close=True); left = subprocess.run(['tasklist', '/FI', 'IMAGENAME eq modelkaizo.exe'] if windows else ['pgrep', '-af', home], capture_output=True, encoding='utf-8', errors='replace').stdout
    with socket.socket() as s: check('modelkaizo.exe' not in left and (windows or not left) and s.connect_ex(('127.0.0.1', port)), 'closing the window ends the program', left)
temporary = {**os.environ, 'TEMP': os.path.join(downloads, 'temp'), 'TMP': os.path.join(downloads, 'temp')}
def chat(browser, link, question, earlier=None):  # one visit of the page
    c = browser.launch_persistent_context(os.path.join(downloads, 'browser'), channel='msedge' if windows else None, env=temporary); p = c.new_page(); wrong = []; p.on('pageerror', lambda e: wrong.append(e.message)); p.set_default_timeout(60000)
    try:
        p.goto(link)
        if earlier:
            p.click('#list .open'); p.wait_for_function('document.querySelectorAll(".bot .body").length == 1'); seen = p.inner_text('#msgs'); check(earlier in seen and ANSWER.strip() in seen, 'the conversation is still there', seen)
        n = p.locator('.bot').count(); p.select_option('#effort', 'off'); p.fill('#text', question); p.click('#go'); p.wait_for_function('n => document.querySelectorAll(".bot").length > n && !document.body.classList.contains("busy")', arg=n)
        said = p.locator('.bot .body').last.inner_text(); check(said.strip() == ANSWER.strip() and not wrong, f'the page answers {question}', f'{said} {wrong}')
    except Exception as e: check(False, question, f'{e}\n{p.inner_text("body")}')
    finally: c.close()

sums = dict(reversed(l.split(maxsplit=1)) for l in open(os.path.join(archives, 'SHA256SUMS.txt'), encoding='utf-8').read().splitlines())
check(sums.get(archive, sums.get('*' + archive)) == hashlib.sha256(open(os.path.join(archives, archive), 'rb').read()).hexdigest(), 'the checksum is right', sums)
if os.path.exists(downloads) or os.path.exists(profile): sys.exit(f'{downloads} or {profile} is there already')
os.makedirs(temporary['TEMP'])
if windows: subprocess.run(['cmd', '/c', 'start', 'msedge', 'about:blank'], env=temporary, check=True, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)  # the browser of this person is open already; the program's page goes there
unpack(); inside = sorted(os.listdir(home)); check(inside == sorted(['THIRD_PARTY.md', 'はじめかた.txt'] + (['modelkaizo.exe', 'start.bat'] if windows else ['LGPL-2.1.txt', 'modelkaizo', 'start.sh'])), 'unpacked', inside)
models = os.path.join(home, 'models'); os.mkdir(models); make(os.path.join(home, 'modelkaizo' + '.exe' * windows), models, 'tiny', 'qwen4exp', SCRIPT)
open(os.path.join(home, 'settings.txt'), 'w', encoding='utf-8').write(f'model={os.path.join("models", "tiny.mkp")}\nport={port}\nram=1\nsearch=off\n')
with sync_playwright() as p:
    before = files()
    end, link = start('starts')
    try: chat(p.chromium, link, '最初の質問'); stop(end)
    except BaseException: end(); raise
    end, link = start('starts again')
    try: chat(p.chromium, link, '次の質問', '最初の質問'); stop(end)
    except BaseException: end(); raise
    new = sorted(f for f, s in files().items() if before.get(f, 0) != s)
ours = [f for f in new if not theirs.search(f) or 'modelkaizo' in f.lower()]; print(f'new or changed outside the folder of the program, besides {len(new) - len(ours)} files of Windows and its browser:', *ours, sep='\n  ')
check([os.path.relpath(f, profile) for f in ours] == ['relay', 'secret'], 'nothing outside the folder but the two keys in the profile', '\n'.join(about(f) for f in ours if not f.startswith(profile)))
print('inside the folder:', *sorted(os.path.relpath(os.path.join(d, f), home) for d, _, l in os.walk(home) for f in l), sep='\n  ')
sys.exit(check.bad != 0)
