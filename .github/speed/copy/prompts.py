# The prompts for go.sh, written into a folder. NAME.text is continued as it stands, NAME.ask is a question in a conversation. The first two are those of engine/tests/release.py.
import os, sys
def put(name, text): open(os.path.join(sys.argv[1], name), 'w', encoding='utf-8', newline='\n').write(text)
rooms = ''.join(f'    "{n}": {{"seats": {k}, "price": {k * 35 + 120}, "open": True}},\n' for n, k in (('harbour', 4), ('garden', 6), ('library', 12), ('terrace', 8), ('cellar', 20), ('gallery', 16)))
put('rooms.text', f'# rooms.py\nROOMS = {{\n{rooms}}}\n\n# rooms.py again, with "price" renamed to "cost" and nothing else changed\nROOMS = {{\n')
put('code.text', 'def moving_average(values, width):\n    """Mean of every `width` neighbours."""\n')
put('python.ask', '''このコードには誤りがあります。直したファイル全体を書いてください。

```python
import csv
from collections import defaultdict


class Ledger:
    """Money that members of a club paid and spent."""

    def __init__(self, path):
        self.path = path
        self.rows = []

    def load(self):
        with open(self.path, newline="", encoding="utf-8") as f:
            for row in csv.DictReader(f):
                self.rows.append((row["name"], row["kind"], row["amount"]))

    def balance(self, name):
        total = 0
        for who, kind, amount in self.rows:
            if who == name:
                if kind == "paid":
                    total += amount
                else:
                    total += amount
        return total

    def totals(self):
        result = defaultdict(int)
        for who, kind, amount in self.rows:
            result[who] += amount if kind == "paid" else -amount
        return dict(result)

    def average(self):
        values = self.totals().values()
        return sum(values) / len(values)

    def report(self):
        for who, amount in sorted(self.totals().items()):
            print(f"{who:20} {amount:10}")


if __name__ == "__main__":
    ledger = Ledger("club.csv")
    ledger.load()
    ledger.report()
    print("average", ledger.average())
```
''')
put('table.ask', 'In this page, turn the list of opening hours into a table and leave everything else as it is. Write the whole page.\n\n```html\n<!DOCTYPE html>\n<html lang="en">\n<head>\n<meta charset="utf-8">\n<title>Harbour Library</title>\n<link rel="stylesheet" href="style.css">\n</head>\n<body>\n<header>\n<h1>Harbour Library</h1>\n<nav><a href="index.html">Home</a> <a href="books.html">Books</a> <a href="contact.html">Contact</a></nav>\n</header>\n<main>\n<p>The library stands next to the old lighthouse. Everybody may read here; to take books home you need a card.</p>\n<h2>Opening hours</h2>\n<ul>\n<li>Monday to Friday: 9 to 18</li>\n<li>Saturday: 10 to 14</li>\n<li>Sunday: closed</li>\n</ul>\n<h2>Getting a card</h2>\n<p>Bring something with your name and address. The card costs nothing and is valid for two years.</p>\n</main>\n<footer><p>Harbour Library, 12 Pier Road</p></footer>\n</body>\n</html>\n```\n')
put('japanese.ask', '''次の文章の誤字を直し、文体を「です・ます」にそろえて、全文を書いてください。

私たちの町には、海沿いに小さな図書館がある。昭和の終わりに立てられた建物で、窓からは港と灯台が見えます。以前は漁業組合の倉庫だったそうだ。
館内には約二万冊の本があり、そのうち三分の一は子供向けの絵本や物語です。毎週土曜日の午後には、地元の高校生が読み聞かせの会を開いている。参加費は無料で、予約も必用ありません。
去年の春から、本の貸し出し機間が二週間から三週間に伸びた。忙しい人でもゆっくり読めるようになったと、利用者からは好評です。返却は駅前の箱でも受け付けている。
''')
