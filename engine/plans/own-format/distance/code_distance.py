# How far a model file is from the ORIGINAL (Qwen4-35B-A3B + the public rank-2 change, float32) on the code documents of
# engine/tests/code_documents.json and 36 more parts of the same test.txt (12 code, 8 Japanese, 8 English, 8 chat, by number, 400 tokens each;
# English parts that are shorter were left out), and what each of them loses on the word that really follows. ONLY="113 117" takes single ones.
#   python3 -I code_distance.py ENGINE MODEL.mkp TEST.txt [ENGINE_OPTIONS...]      needs numpy; TEST.txt: from engine/make/texts.py
# The .npz files have the original's 64 most likely tokens for each word, with their log-probabilities. Their ids are mixed with a key made from the
# document's own tokens, so that the file does not show the text. All that is outside the 64 counts as one event, so KL and TV are lower bounds.
import hashlib, os, subprocess, sys, tempfile, numpy as np
GROUPS = (('unpicked', (81, 85, 89, 93, 97, 101, 105, 109)), ('worst', (5, 77, 33, 45)), ('best', (9, 37, 49, 69)),
          ('code, more', range(113, 158, 4)), ('Japanese', range(112, 141, 4)), ('English', (114, 122, 126, 130, 134, 142, 146, 154)), ('chat', range(115, 144, 4))); WORDS = 400
def line(ids): return ' '.join(map(str, ids)).encode()
def key(ids, n): h = line(ids); return np.frombuffer(b''.join(hashlib.sha256(h + b'/%d' % i).digest() for i in range(n // 8 + 1)), '<u4')[:n]
def tokens(engine, model, part): return [int(x) for x in subprocess.run([engine, 'tokenize', model], input=part.replace('\r\n', '\n').replace('\r', '\n').encode(), capture_output=True, check=True).stdout.split()][:WORDS]
def score(lp, ids, ref):  # lp: log-probabilities [word][token]; gives loss, KL, TV, same best word
    top = (ref['ids'].reshape(-1) ^ key(ids, ref['ids'].size)).reshape(ref['ids'].shape).astype(np.int64); r = ref['lp'].astype(float); c = np.take_along_axis(lp, top, 1); q = np.exp(c)
    rest = np.exp(lp); np.put_along_axis(rest, top, 0, 1); rest = np.maximum(rest.sum(1), 1e-300); p, pr = np.exp(r), np.exp(ref['rest'].astype(float)); n = len(ids) - 1
    kl = (p * (r - c)).sum(1) + pr * (ref['rest'] - np.log(rest)); tv = (np.abs(p - q).sum(1) + np.abs(pr - rest)) / 2
    return -lp[np.arange(n), ids[1:]].mean(), kl[:n].mean(), tv[:n].mean(), 100 * (lp.argmax(1) == top[:, 0])[:n].mean()
def main():
    engine, model, text = sys.argv[1:4]; parts = open(text, encoding='utf8', newline='').read().split('\f'); here = os.path.dirname(os.path.abspath(__file__)); z = {k: v for f in ('code_original.npz', 'more_original.npz') for k, v in np.load(os.path.join(here, f)).items()}; only = os.environ.get('ONLY', '').split()
    print(f'{"document":10} {"original":>9} {"this file":>9} {"loss diff":>9} {"KL":>8} {"TV":>7} {"same best %":>11}   today: loss diff, KL')
    for name, group in GROUPS:
        rows = []
        for n in group:
            if only and str(n) not in only: continue
            ids = tokens(engine, model, parts[n]); assert hashlib.sha256(line(ids)).hexdigest() == str(z[f'{n}.sum']), f'test-{n}: other tokens than the original read'
            with tempfile.TemporaryDirectory() as t:
                open(t + '/ids', 'wb').write(line(ids)); r = subprocess.run([engine, 'eval', model, '--ids', t + '/ids', '--logits', t + '/logits', *sys.argv[4:]], capture_output=True); assert r.returncode == 0, r.stderr.decode()
                x = np.fromfile(t + '/logits', '<f4').reshape(len(ids), -1).astype(float)
            x -= x.max(1, keepdims=True); x -= np.log(np.exp(x).sum(1, keepdims=True)); loss, kl, tv, best = score(x, ids, {k: z[f'{n}.{k}'] for k in ('ids', 'lp', 'rest')}); o, tl, tk = z[f'{n}.loss'], z[f'{n}.today_loss'], z[f'{n}.today_kl']
            rows.append((o, loss, loss - o, kl, tv, best, tl - o, tk)); print('test-%-5d %9.4f %9.4f %+9.4f %8.4f %7.4f %11.1f   %+.4f %.4f' % (n, *rows[-1]), flush=True)
        if rows: a = np.array(rows); d = a[:, 3] - a[:, 7]; e = d.std(ddof=1) / len(d) ** .5 if len(d) > 1 else 0; print('%-10s %9.4f %9.4f %+9.4f %8.4f %7.4f %11.1f   %+.4f %.4f' % (name, *a.mean(0)), f'  KL against today {a[:, 3].mean() / a[:, 7].mean():.3f} ({d.mean():+.4f} +- {e:.4f}), nearer in {(a[:, 3] < a[:, 7]).sum()} of {len(a)}')
if __name__ == '__main__': main()
