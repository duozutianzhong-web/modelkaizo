# python3 pages.py BUILD/modelkaizo MODEL.mkp 1 10: ten requests with the real model for what Obsidian has beside plain notes: canvases, bases, an overview,
# callouts, drawings, math, footnotes, links to a line and to a note. The vault and the way of asking are those of sixty.py.
import json, re
from sixty import *
def page(end, f): return lambda a, t: any(p.endswith(end) and p not in VAULT and f(a[p]) for p in a)
def canvas(cards, arrows, *words):
    def right(s):
        j = json.loads(s); ids = {n['id'] for n in j['nodes']}; return len([n for n in j['nodes'] if n['type'] != 'group']) >= cards and len(j['edges']) >= arrows and all(e['fromNode'] in ids and e['toNode'] in ids for e in j['edges']) and all(re.search(w, s) for w in words)
    return page('.canvas', right)
base = lambda *words: page('.base', lambda s: 'views:' in s and all(re.search(w, s, re.M) for w in words))
md = lambda *words: page('.md', lambda s: all(re.search(w, s, re.M) for w in words))
P = [
    do('「引っ越し」というキャンバスを作って。荷造り、住所変更、掃除の3枚のカードを、この順に矢印でつないで', [NEW], canvas(3, 2, '荷造り', '住所変更', '掃除')),
    do('「京都」というキャンバスに、旅行のノートと「宿を予約」というカードを置いて、矢印でつないで', [NEW], canvas(2, 1, r'"file":"旅行\.md"', '宿を予約')),
    do('仕事フォルダのノートを、名前とstatusの列で表にするベース「仕事の表.base」を作って', [NEW], base(r'file\.inFolder\("仕事"\)', r'- file\.name', r'- status')),
    do('タグが仕事で、statusがdoneでないノートを、更新日の新しい順に並べるベース「進行中」を作って', [NEW], base(r'file\.hasTag\("仕事"\)', r'status != "done"', r'file\.mtime', 'DESC')),
    do('仕事フォルダのノートへのリンクを全部まとめた目次のノート「仕事の目次」を作って', [NEW], md(r'\[\[週次会議\]\]', r'\[\[企画書 しおり\]\]', r'\[\[田中商事\]\]')),
    do('旅行のノートに「注意」のコールアウトで「宿の予約は早めに」と足して', [TRIP], line(TRIP, r'^> \[!\w+\]'), line(TRIP, r'^> .*宿の予約は早めに'), has(TRIP, '予算は6万円')),
    do('「お茶のいれ方」というノートを作って、お湯を沸かす、葉を入れる、2分待つ、注ぐ、の流れをmermaidの図で書いて', [NEW], md(r'^```mermaid\n', '沸か', '注ぐ', r'\n```\s*$')),
    do('「円」というノートを作って、円の面積の公式を数式で書いて', [NEW], md(r'\$[^$]*\\?pi[^$]*r\s*\^\s*\{?2[^$]*\$|\$[^$]*π[^$]*r[^$]*\$')),
    do('今日のノートに「[[週次会議]]の発売日を確認する」と足して', [T], has(T, VAULT[T].rstrip('\n'), '[[週次会議]]', '発売日')),
    do('「猫の薬」というノートを作って「朝に半錠」と書き、「かかりつけはみなみ動物病院」という脚注を付けて', [NEW], md(r'半錠.*\[\^\w+\]', r'^\[\^\w+\]: .*みなみ動物病院')),
    # written after the first ten had been looked at
    do('買い物リストを使って、「週末」というキャンバスに牛乳と卵のカードを作り、「食料」というグループに入れて', [NEW], canvas(2, 0, '牛乳', '卵', r'"type":"group","label":"食料"')),
    do('「田中商事」と「週次会議」のノートを並べて、「議題」という言葉を付けた矢印でつないだキャンバスを作って。名前は「商談」', [NEW], canvas(2, 1, r'"file":"仕事/田中商事\.md"', r'"file":"仕事/週次会議\.md"', r'"label":"議題"')),
    do('友人フォルダのノートをカード表示で見せるベース「友だち」を作って', [NEW], base(r'file\.inFolder\("友人"\)', r'type: cards')),
    do('車のノートの最後に、ヒントのコールアウトで「空気圧は月に一度見る」と書いて', [CAR], line(CAR, r'^> \[!tip\]'), line(CAR, r'^> .*空気圧は月に一度見る'), has(CAR, '205/55R16')),
    do('「二次方程式」というノートに解の公式を数式で書いて', [NEW], md(r'\$[^$]*sqrt[^$]*\$')),
    do('日記フォルダのノートの一覧を「日記の目次」というノートに作って', [NEW], md(r'\[\[' + day(), r'\[\[' + day(-1), r'\[\[' + day(-2))),
    # after sixteen of sixteen: what is there is changed, in the words of a second message
    do(['「荷物」というキャンバスに、服、本、食器の3枚のカードを作って', 'そこに「鍵」のカードを足して、食器から矢印でつないで'], [NEW], canvas(4, 1, '服', '本', '食器', '鍵')),
    do(['「予定」というキャンバスに、月曜 -> 火曜 -> 水曜 と矢印でつないだカードを作って', '火曜のカードを「休み」に書き換えて'], [NEW], canvas(3, 2, '月曜', '休み', '水曜'), page('.canvas', lambda s: '火曜' not in s)),
    do(['仕事のタグが付いたノートの表「仕事一覧.base」を作って', '同じベースにカード表示も足して'], [NEW], base(r'file\.hasTag\("仕事"\)', r'type: table', r'type: cards')),
    do(['「案」というキャンバスに、赤、青、緑のカードを作って', '青のカードを消して'], [NEW], canvas(2, 0, '赤', '緑'), page('.canvas', lambda s: '青' not in s)),
]
if __name__ == '__main__': main(P)
