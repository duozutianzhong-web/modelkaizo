# The text of a release, out of the list of changes that the program shows, too: release_notes.py v1.2.3, or `newest` for a rehearsal. Fails if the list is not in order
# or does not begin with this version and its date. The program reads the points after "- " and nothing else.
import json, os, re, sys

HOME = 'https://github.com/duozutianzhong-web/modelkaizo'
def number(v): return tuple(map(int, v.split('.')))
def read(path=os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'web', 'changes.json')):
    with open(path, encoding='utf-8') as f: versions = json.load(f)
    for i, v in enumerate(versions):
        what = f'web/changes.json, {v.get("version")}: '
        if set(v) != {'version', 'date', 'changes'} or not re.fullmatch(r'\d{1,6}(\.\d{1,6}){2}', v['version']): raise ValueError(what + 'needs a version like 1.2.3, a date and changes')
        if not re.fullmatch(r'20\d\d-[01]\d-[0-3]\d' + ('|' if i == 0 else ''), v['date']): raise ValueError(what + 'needs a date like 2027-01-31; only the newest may have none yet')
        if not 1 <= len(v['changes']) <= 20 or not all(isinstance(c, str) and c == c.strip() and 0 < len(c) <= 200 and '\n' not in c for c in v['changes']): raise ValueError(what + 'needs 1 to 20 changes of one line each')
        if i and number(v['version']) >= number(versions[i - 1]['version']): raise ValueError(what + 'the newest version comes first')
    return versions
def notes(tag, versions):
    v = versions[0]; tag = 'v' + v['version'] if tag == 'newest' else tag
    if tag != 'v' + v['version'] or not v['date']: raise ValueError(f'web/changes.json begins with {v["version"]} ({v["date"] or "no date"}), but the tag is {tag}')
    return '## 変わったこと\n\n' + ''.join(f'- {c}\n' for c in v['changes']) + f'''
## はじめて使う方

Windowsは`modelkaizo-windows.zip`を、Linuxは`modelkaizo-linux.tar.gz`をダウンロードして展開し、中の`start.bat`(Linuxでは`start.sh`)を開きます。詳しくは[はじめかた]({HOME}/blob/{tag}/docs/%E3%81%AF%E3%81%98%E3%82%81%E3%81%8B%E3%81%9F.md)をご覧ください。

## もう使っている方

チャット画面に出る「更新する」を押すだけです。ダウンロードは要りません。
'''

if __name__ == '__main__':
    sys.stdout.reconfigure(encoding='utf-8')
    try: print(notes(sys.argv[1], read()), end='')
    except ValueError as e: sys.exit(str(e))
