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
## はじめかた

Windowsは`modelkaizo-windows.zip`、Linuxは`modelkaizo-linux.tar.gz`を、下の「Assets」からダウンロードします。

1. Windowsでは、ZIPファイルを右クリックして「すべて展開」を選びます。Linuxでは、ファイルを展開します。
2. できたフォルダの`start.bat`をダブルクリックします(Linuxでは、端末で`./start.sh`)。
3. 青い画面で「WindowsによってPCが保護されました」と出たら、このページからダウンロードしたものだと確かめて、「詳細情報」→「実行」を押します。発行元の署名がないプログラムなので、Windows 11の「スマート アプリ コントロール」が入っているPCでは、始まらないことがあります。
4. 質問に答えると、モデルのダウンロードが始まります。大きさは28.6GBで、SSDに約30GBの空きが必要です。終わると、そのままチャット画面が開きます。途中で切れたり閉じたりしても、もう一度`start.bat`を開けば続きから始まります。

詳しい説明は[はじめかた]({HOME}/blob/{tag}/docs/%E3%81%AF%E3%81%98%E3%82%81%E3%81%8B%E3%81%9F.md)にあります。{'もう使っている方は、チャット画面に出る「更新する」を押すだけです。' if len(versions) > 1 else ''}

標準のモデルは、研究用に、質問を断りにくくしたものです。危険な内容や誤った内容でも答えることがあります。モデルの配布元は、ほかの人に使わせるなら別の安全策を加えるよう求めています。

プログラムの中の仮想PCには、Linuxカーネルが入っています(GPL-2.0)。そのソースコードは、下の「Assets」の`linux-kernel-sources.tar`です。使うだけなら、ダウンロードはいりません。
'''

if __name__ == '__main__':
    sys.stdout.reconfigure(encoding='utf-8')
    try: print(notes(sys.argv[1], read()), end='')
    except ValueError as e: sys.exit(str(e))
