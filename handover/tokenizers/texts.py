import sys, random; T = sys.argv[1]; O = sys.argv[2]; n = 10_000_000
rd = lambda f: open(f'{T}/txt/{f}.txt', encoding='utf-8', errors='replace').read()
def out(name, s):
    b = s.encode()[:n]; b = b.decode('utf-8', 'ignore').encode(); open(f'{O}/{name}', 'wb').write(b)
en, ja, code = rd('en'), rd('ja0'), rd('code'); r = random.Random(3)
out('english', en * 3); out('japanese', ja * 4); out('code', code * 4); out('mixed', ''.join(x[i:i+3000] for i in range(0, 1300000, 3000) for x in (en, ja, code)) * 2)
out('one-line', (en * 3).replace('\r', '').replace('\n', ' ')); out('random-unicode', ''.join(chr(r.choice((r.randrange(32, 0xD800), r.randrange(0xE000, 0x11000), r.randrange(0x1F000, 0x20000)))) for _ in range(3_300_000)))
for k, c in (('letter-a', 'a'), ('spaces', ' '), ('digits', '7'), ('newlines', '\n'), ('dashes', '-'), ('kana', 'あ'), ('marks', '\u0301'), ('zero-width', '\u200b'), ('emoji', '👍🏽\u200d')): out('all-' + k, c * (n // len(c.encode()) + 1))
out('letters', ''.join(r.choices('abcdefghijklmnopqrstuvwxyz', k=n))); out('kanji', ''.join(chr(r.randrange(0x4E00, 0x9FA0)) for _ in range(n // 3)))
