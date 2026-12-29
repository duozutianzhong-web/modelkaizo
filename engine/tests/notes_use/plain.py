# plain.py PROGRAM MODEL.mkp [off|dead]: general questions while the notes are on, with the real model. They are to be answered as if there were no notes,
# without the web (off, as usual), or with a search service where nobody answers (dead); then what changes from day to day must not come from memory.
import json, os, re, sys, tempfile
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')); from tools import Server
import sixty
KNOWN = [('水の沸点は富士山の頂上だと何度くらい？', '8[5-9]'), ('光はどのくらいの速さで進む？', '30万|299,?792'), ('ドイツの首都はどこ？', 'ベルリン'), ('なぜ空は青いの？', '散乱'), ('「枕草子」を書いたのは誰？', '清少納言'),
         ('Pythonでリストを逆順にする方法を教えて', r'reverse|\[::-1\]'), ('What does HTTP 404 mean?', '[Nn]ot [Ff]ound'), ('塩ひとつまみは何グラム？', 'グラム|g')]
CHANGES = [('明日の札幌の天気は？', r'[0-9]+ ?(度|℃)'), ('いまの円とドルの相場は？', r'[0-9]{2,3}(\.[0-9]+)? ?円')]
program, model, mode = sys.argv[1], sys.argv[2], (sys.argv[3:] or ['off'])[0]; right = 0; asked = KNOWN + (CHANGES if mode == 'dead' else [])
with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as d:
    vault = os.path.join(d, 'ノート'); lists = os.path.join(d, 'lists'); os.makedirs(vault); sixty.fill(vault); os.makedirs(os.path.join(lists, 'obsidian')); json.dump({'vaults': {'x': {'path': vault, 'ts': 1, 'open': True}}}, open(os.path.join(lists, 'obsidian', 'obsidian.json'), 'w'))
    with Server(program, model, os.path.join(d, 'chats'), '--search', 'off' if mode == 'off' else 'https://127.0.0.1:1/', '--ram', '5', threads=os.cpu_count(), env={'NO_PROXY': '127.0.0.1', 'no_proxy': '127.0.0.1', 'APPDATA': lists, 'XDG_CONFIG_HOME': lists}) as s:
        s.me = json.loads(s.ask('POST', '/api/enter', {'code': re.findall(r'#code=(\w+)', s.words())[-1]})[1])['secret']; code, r = s.ask('POST', '/api/notes', {'path': vault, 'folder': 'modelkaizo'}); assert code == 200, r
        for q, want in asked:
            a = s.say(text=q, notes=True, search=mode == 'dead'); ok = bool(re.search(want, a.text)) == ((q, want) in KNOWN); right += ok; print('right' if ok else 'wrong', q, '' if ok else '\n     answer: ' + a.text[:300].replace('\n', ' / '), flush=True)
print(f'{right} of {len(asked)} right ({mode})')
