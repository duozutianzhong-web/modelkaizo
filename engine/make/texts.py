# Calibration and test text for `weights record`: Japanese, code, English prose and conversations with thinking in turns, from public sources.
#   python3 -I texts.py FOLDER CODE_FOLDER...
# FOLDER keeps what is downloaded and gets calibration.txt and test.txt, documents apart with a form feed. No document is in both.
import json, os, random, subprocess, sys, zlib
out, code = sys.argv[1], sys.argv[2:]; R = 'https://huggingface.co/datasets/'; random.seed(1)
def get(name, path, size):  # the first bytes of a public file
    p = os.path.join(out, name)
    if not os.path.exists(p): subprocess.run(['curl', '-fsSL', '-m', '120', '-r', f'0-{size - 1}', '-o', p, R + path], check=True)
    with open(p, 'rb') as f: return f.read()
def pages(b): return [json.loads(x)['text'] for x in zlib.decompressobj(31).decompress(b).decode('utf8', 'ignore').split('\n')[:-1]]
def talk(q, think, a): return f'<|im_start|>user\n{q}<|im_end|>\n<|im_start|>assistant\n<think>\n{think}\n</think>\n\n{a}<|im_end|>\n'
ja = [t for t in pages(get('ja.gz', 'allenai/c4/resolve/main/multilingual/c4-ja.tfrecord-00000-of-01024.json.gz', 3000000)) if len(t) > 700 and sum('\u3041' <= c <= '\u3096' for c in t) > .3 * len(t)]
en = [t for t in pages(get('en.gz', 'allenai/c4/resolve/main/en/c4-train.00000-of-01024.json.gz', 1500000)) if len(t) > 1500]
chat = []; b = get('med.json', 'FreedomIntelligence/medical-o1-reasoning-SFT/resolve/main/medical_o1_sft.json', 2000000).decode('utf8', 'ignore'); at = b.index('{')
while True:
    try: x, at = json.JSONDecoder().raw_decode(b, at); at = b.index('{', at); chat.append(talk(x['Question'], x['Complex_CoT'], x['Response']))
    except ValueError: break
chat = random.sample(chat, 200)
for l in get('limo.jsonl', 'GAIR/LIMO/resolve/main/limo.jsonl', 2000000).decode('utf8', 'ignore').split('\n')[:-1]: x = json.loads(l); chat.append(talk(x['question'], x['solution'][:2200], 'The answer is ' + x['answer']))
files = sorted(os.path.join(r, f) for c in code for r, _, fs in os.walk(c) for f in fs if f.endswith(('.py', '.cpp', '.h', '.js', '.ts', '.rs', '.go', '.c', '.sh', '.css')) and 3000 < os.path.getsize(os.path.join(r, f)) < 200000)
src = []
for f in random.sample(files, min(len(files), 1500)):
    with open(f, encoding='utf8', errors='ignore') as h: t = h.read()
    src.append(t[t.rfind('\n', 0, random.randrange(max(1, len(t) - 3000))) + 1:])
kinds = [ja, src, en, chat]
for k in kinds: random.shuffle(k)
n = min(map(len, kinds)); cut = n // 5
for name, a, e in (('test', 0, cut), ('calibration', cut, n)):
    with open(os.path.join(out, name + '.txt'), 'w', encoding='utf8') as f: f.write('\f'.join(k[i][:3500].replace('\f', '') for i in range(a, e) for k in kinds))
print([len(k) for k in kinds], 'documents;', n, 'of each used,', cut, 'of them for the test')
