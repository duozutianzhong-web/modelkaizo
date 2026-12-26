# Where the time of a copied answer goes: table.py PASSES OUTPUT [IDS] [FIRST NEXT SSD_FIRST SSD_NEXT]
# PASSES: written with passes.patch. OUTPUT: what `modelkaizo eval` printed. IDS: the file given with --ids, if no "asked:" line is in the output.
# The four numbers are the ms that a pass should take: the first token and each further one, without the SSD and waiting for it. Otherwise those of the 5 GB split in engine/RESEARCH.md.
import collections, difflib, os, re, sys
files = [a for a in sys.argv[1:] if not re.fullmatch(r'[\d.]+', a)]; cost = [float(a) for a in sys.argv[1:] if re.fullmatch(r'[\d.]+', a)]; out = open(files[1], encoding='utf-8', errors='replace').read(); MOST = 16
line = lambda name: next(([int(x) for x in l.split()[1:]] for l in out.splitlines() if l.startswith(name)), None)
prompt = line('asked:') or [int(x) for x in open(files[2]).read().split()]; made = line('gen:'); text = prompt + made; kernels = re.search(r'kernels (\w+)', out)[1]
C1, C, S1, S = cost or {'avx512': (63.2, 10.6, 15.7, 9.7)}.get(kernels, (76.4, 19.3, 11.5, 5.8)); fixed, each = C1 - C + S1 - S, C + S

class Echo:  # the latest place, as Echo::latest in decode.cpp without its limits
    def __init__(s): s.at = {}, {}; s.done = 0
    def learn(s, n):
        for e in range(s.done + 1, n + 1):
            for at, k in zip(s.at, (8, 3)):
                if e >= k: at[tuple(text[e - k:e])] = e
        s.done = max(s.done, n)
    def next(s, n, tail):  # what stands behind the latest place that ends like text[:n] + tail
        for at, k in zip(s.at, (8, 3)):
            end = tuple((text[max(0, n - k):n] + tail)[-k:]); p = at.get(end)
            if p is not None: return (text[p] if p < n else tail[p - n]), p
        return None, None

rows = []; pos = len(prompt); echo = Echo()
for l in open(files[0]):
    f = l.split(); n, keep, copied, guessed = map(int, f[:4]); ms = [float(x) for x in f[5:11]]; x = [int(t) for t in f[18:]]; echo.learn(pos)
    if pos >= len(text): break
    if x[0] != text[pos]: sys.exit(f'the passes do not belong to this output (token {pos - len(prompt)})')
    after = 0; tail = x[:]  # right tokens that copying would have had for the rest of the pass
    while keep == n and len(tail) < MOST and pos + len(tail) < len(text) and echo.next(pos, tail)[0] == text[pos + len(tail)]: tail.append(text[pos + len(tail)]); after += 1
    why = f[4] if keep == n else 'wrong-copy' if keep > guessed else 'wrong-guess'
    if keep < n and x[keep] == (text[pos + keep:] + [None])[0]: why = 'end'
    rows.append(dict(n=n, keep=keep, copied=copied, guessed=guessed, why=why, draft=ms[0], ms=ms[1], ssd=ms[3], mb=ms[4] + ms[5], miss=int(f[11]), after=after, pause=f[4] == 'not-worth-a-guess' and n == 1 and int(f[17]) > 0)); pos += keep

kept = sum(r['keep'] for r in rows); passes = len(rows); total = sum(r['ms'] + r['draft'] for r in rows); per = lambda x: x / kept
print(f'{kernels}: {kept} tokens in {passes} passes, {total / kept:.1f} ms a token = {1000 * kept / total:.1f} tok/s; {kept / passes:.2f} kept of {sum(r["n"] for r in rows) / passes:.2f} computed in a pass; expected {C1} + {C} ms and {S1} + {S} for the SSD')
runs = [len(x) for x in ''.join('p' if r['pause'] else ' ' for r in rows).split()]; q = [r for r in rows if r['pause']]; r = rows[0]
print(f'pauses (one token at a time, because guessing was judged not worth it before): {len(q)} of {passes} passes, {per(sum(r["ms"] for r in q)):.1f} ms a token, longest {max(runs, default=0)} in a row; copying would have had {sum(r["after"] for r in q)} right tokens there')
print(f'first pass: {r["ms"] + r["draft"]:.0f} ms (making guesses {r["draft"]:.0f}) for {r["keep"]} of {r["n"]} tokens, {r["copied"]} copied, {r["guessed"]} guessed; a pass of one token {C1 + S1:.0f}')
right = 0; echo = Echo()
for i in range(len(prompt), len(text) - 1): echo.learn(i); right += echo.next(i, [text[i]])[0] == text[i + 1]
same = sum(b.size for b in difflib.SequenceMatcher(None, prompt, made, False).get_matching_blocks() if b.size > 1)
print(f'can be copied: {100 * same / len(made):.0f}% of the answer stands in the question in the same order; the latest place that looks alike names {100 * right / max(1, len(made) - 1):.0f}% of the tokens rightly; copied and right {100 * sum(max(0, r["keep"] - 1 - r["guessed"]) for r in rows) / kept:.0f}%')
MEANING = {'longest': 'the longest pass was reached', 'no-place': 'no earlier place found', 'copy-unsure': 'copying thought too unsure', 'block-first': 'copying possible, the look-ahead block went first', 'not-worth-a-guess': 'a guess thought not worth its time',
    'guess-unsure': 'the guess thought too unsure', 'no-guess': 'the look-ahead block had no guess', 'wrong-copy': 'a copied token was wrong', 'wrong-guess': 'a guessed token was wrong', 'end': 'the answer ended'}
print(f'\nTime by cause, ms for each token kept{"":13}passes  kept  too short  for nothing  copies left out in a pass'); lost = collections.Counter()
for why in sorted(MEANING, key=lambda w: -sum(fixed * (1 - r['keep'] / MOST) + each * (r['n'] - r['keep']) for r in rows if r['why'] == w)):
    q = [r for r in rows if r['why'] == why]
    if not q: continue
    a, b = per(sum(fixed * (1 - r['keep'] / MOST) for r in q)), per(sum(each * (r['n'] - r['keep']) for r in q)); lost[why] = a + b
    print(f'  {MEANING[why]:50}{len(q):4}{sum(r["keep"] for r in q) / len(q):6.1f}{a:11.1f}{b:13.1f}{sum(r["after"] for r in q) / len(q):15.1f}')
extra = {'making guesses': per(sum(r['draft'] for r in rows)), 'computing longer than expected': per(sum(r['ms'] - r['ssd'] - C1 - C * (r['n'] - 1) for r in rows)), 'waiting for the SSD longer than expected': per(sum(r['ssd'] - S1 - S * (r['n'] - 1) for r in rows))}
for k, v in extra.items(): print(f'  {k:50}{v:21.1f}')
print(f'  {f"only passes of {MOST} right tokens":50}{fixed / MOST + each:21.1f}\n  {"sum":50}{fixed / MOST + each + sum(lost.values()) + sum(extra.values()):21.1f}')
print('\ntokens in the pass   passes  computing: ms, expected   SSD: ms, expected    MB  experts read')
for a, b in ((1, 1), (2, 2), (3, 3), (4, 4), (5, 6), (7, 8), (9, 12), (13, 16)):
    q = [r for r in rows if a <= r['n'] <= b]; m = lambda f: sum(map(f, q)) / len(q)
    if q: print(f'{a if a == b else f"{a}-{b}":>12}{len(q):15}{m(lambda r: r["ms"] - r["ssd"]):15.0f}{m(lambda r: C1 + C * (r["n"] - 1)):10.0f}{m(lambda r: r["ssd"]):10.0f}{m(lambda r: S1 + S * (r["n"] - 1)):10.0f}{m(lambda r: r["mb"]):9.0f}{m(lambda r: r["miss"]):10.0f}')
