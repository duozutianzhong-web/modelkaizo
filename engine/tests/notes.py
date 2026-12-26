# Obsidian: python notes.py PROGRAM. Who may write into the vault, on a server with a made-up one.
import os, re, shutil, subprocess, sys, tempfile
from tools import Checks, Server, json, make
check = Checks(); web = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'web')

def own(s): s.me = json.loads(s.ask('POST', '/api/enter', {'code': re.findall(r'#code=(\w+)', s.words())[-1]})[1])['secret']; return s
def files(d): return sorted(os.path.relpath(os.path.join(a, f), d) for a, _, l in os.walk(d) for f in l)

def saving(program, pack, d):
    vault = os.path.join(d, 'ノート'); os.makedirs(vault); lists = tempfile.mkdtemp(dir=d); os.makedirs(os.path.join(lists, 'obsidian')); open(os.path.join(lists, 'obsidian', 'obsidian.json'), 'w', encoding='utf-8').write(json.dumps({'vaults': {'x': {'path': vault, 'ts': 1}}}))
    with Server(program, pack, os.path.join(d, 'chats'), env={'APPDATA': lists, 'XDG_CONFIG_HOME': lists}) as s:
        other = s.me; own(s); note = {'title': 'a: b?', 'text': '# 猫\n'}; choice = {'path': vault, 'folder': 'modelkaizo'}
        n = s.get('/api/notes'); check(n['vault'] == '' and [v['name'] for v in n['vaults']] == ['ノート'] and s.get('/api/status')['vault'] == '', 'Obsidian\'s own list is offered', n)
        check(s.ask('POST', '/api/notes/save', note)[0] == 400 and not files(vault), 'nothing is written before one is chosen')
        refused = lambda what, **head: check([s.ask(m, p, b, head)[0] for m, p, b in (('GET', '/api/notes', None), ('POST', '/api/notes', choice), ('POST', '/api/notes/save', note))] == [403] * 3 and not files(vault), what)
        for chosen in (False, True):
            if chosen: code, r = s.ask('POST', '/api/notes', choice); check(code == 200 and s.get('/api/status')['vault'] == 'ノート', 'chosen', r)
            refused('another web site is refused', Origin='https://evil.example'); refused('a page that another site shows, too', **{'Sec-Fetch-Site': 'cross-site'}); refused('another name for this PC', Host='evil.example'); refused('the relay', **{'x-relay': '1'}); refused('somebody else at this PC', **{'X-Secret': other})
            check('vault' not in json.loads(s.ask('GET', '/api/status', head={'X-Secret': other})[1]), 'who does not learn of a vault either')
        if shutil.which('node'):
            link = subprocess.run([program, 'link'], capture_output=True, encoding='utf-8', env=s.env, timeout=60).stdout.strip()[2:]
            script = 'const [w, port, link, secret, ...bodies] = process.argv.slice(1), { tunnel } = await import(w), plain = fetch; globalThis.fetch = (u, o) => plain(`http://127.0.0.1:${port}${u}`, o); const go = tunnel(link, secret), post = (u, body) => go(u, { method: "POST", headers: { "Content-Type": "application/json" }, body }); console.log((await go("/api/chats")).status, (await go("/api/notes")).status, (await post("/api/notes", bodies[0])).status, (await post("/api/notes/save", bodies[1])).status, "vault" in await (await go("/api/status")).json());'
            r = subprocess.run(['node', '--input-type=module', '-e', script, 'file://' + os.path.abspath(os.path.join(web, 'tunnel.js')), str(s.port), link, s.me, json.dumps(choice), json.dumps(note)], capture_output=True, encoding='utf-8', timeout=60); check(r.stdout.split() == ['200', '403', '403', '403', 'false'] and not files(vault), 'even the own person not through the relay', r.stdout + r.stderr[-500:])
        code, r = s.ask('POST', '/api/notes/save', note); r = json.loads(r); check(code == 200 and r['file'] == 'modelkaizo/a b.md' and r['url'].startswith('obsidian://open?vault=%E3%83%8E%E3%83%BC%E3%83%88&file=modelkaizo%2Fa%20b') and open(os.path.join(vault, r['file']), encoding='utf-8').read() == note['text'], 'saved', r)
        check(json.loads(s.ask('POST', '/api/notes/save', note)[1])['file'] == 'modelkaizo/a b 2.md' and s.ask('POST', '/api/notes', {'path': vault, 'folder': '../x'})[0] == 400, 'a second one gets a number'); s.end(); s.start(); check(s.get('/api/notes')['vault'] == 'ノート', 'still chosen after a new start')
        s.ask('POST', '/api/notes', {'path': '', 'folder': 'x'}); check(s.get('/api/status')['vault'] == '', 'none again')
    with Server(program, pack, os.path.join(d, 'shared'), '--shared') as s: check(s.ask('GET', '/api/notes')[0] == 403 and 'vault' not in s.get('/api/status'), 'a shared engine has none')

if __name__ == '__main__':
    program = os.path.abspath(sys.argv[1])
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as d: check.attempt('saving, to its end', lambda: saving(program, make(program, d, 'm', 'qwen4exp'), os.path.join(d, 'saving')))
    print(f'{check.bad} failed' if check.bad else 'all passed'); sys.exit(bool(check.bad))
