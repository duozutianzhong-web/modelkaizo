# Calibration and test text for `weights record`: Japanese, code, English prose and conversations with thinking in turns, from public sources
# at fixed versions, so that it is the same everywhere.
#   python3 -I texts.py FOLDER
# FOLDER keeps what is downloaded and gets calibration.txt and test.txt, documents apart with a form feed. No document is in both.
import json, os, random, subprocess, sys, zlib
out = sys.argv[1]; random.seed(1); os.makedirs(out, exist_ok=True)
def get(name, repo, version, path, size=0):  # a public file, or its first bytes
    p = os.path.join(out, name)
    if not os.path.exists(p): subprocess.run(['curl', '-fsSL', '--retry', '5', '-m', '300', *(['-r', f'0-{size - 1}'] if size else []), '-o', p + '.part', f'https://huggingface.co/datasets/{repo}/resolve/{version}/{path}'], check=True); os.replace(p + '.part', p)
    with open(p, 'rb') as f: return f.read()
def pages(b): return [json.loads(x)['text'] for x in zlib.decompressobj(31).decompress(b).decode('utf8', 'ignore').split('\n')[:-1]]
def talk(q, think, a): return f'<|im_start|>user\n{q}<|im_end|>\n<|im_start|>assistant\n<think>\n{think}\n</think>\n\n{a}<|im_end|>\n'
ja = [t for t in pages(get('ja.gz', 'allenai/c4', '1588ec454efa1a09f29cd18ddd04fe05fc8653a2', 'multilingual/c4-ja.tfrecord-00000-of-01024.json.gz', 3000000)) if len(t) > 700 and sum('\u3041' <= c <= '\u3096' for c in t) > .3 * len(t)]
en = [t for t in pages(get('en.gz', 'allenai/c4', '1588ec454efa1a09f29cd18ddd04fe05fc8653a2', 'en/c4-train.00000-of-01024.json.gz', 1500000)) if len(t) > 1500]
chat = []; b = get('med.json', 'FreedomIntelligence/medical-o1-reasoning-SFT', 'fc2c9e8a37b38f38da6d449564a8c350b244aef4', 'medical_o1_sft.json', 2000000).decode('utf8', 'ignore'); at = b.index('{')
while True:
    try: x, at = json.JSONDecoder().raw_decode(b, at); at = b.index('{', at); chat.append(talk(x['Question'], x['Complex_CoT'], x['Response']))
    except ValueError: break
chat = random.sample(chat, 200)
for l in get('limo.jsonl', 'GAIR/LIMO', 'b60f4462da9d927930b9c9bd43399cf875564416', 'limo.jsonl', 2000000).decode('utf8', 'ignore').split('\n')[:-1]: x = json.loads(l); chat.append(talk(x['question'], x['solution'][:2200], 'The answer is ' + x['answer']))
src, files = [], []
for l in 'python c++ javascript typescript java go rust c html css sql shell'.split():
    for x in get(l + '.json', 'bigcode/the-stack-smol-xs', '1e3dd39b39787bddb20d7008e4d71c330d99f55b', f'data/{l}/data.json').decode('utf8', 'ignore').split('\n'):
        t = json.loads(x)['content'] if x else ''
        if len(t) > 300: files.append(t)
        if len(t) > 1500 and len(t) < 200 * t.count('\n'): src.append(t[t.rfind('\n', 0, random.randrange(max(1, len(t) - 3000))) + 1:])
kinds = [ja, src, en, chat]
for k in kinds: random.shuffle(k)
n = min(map(len, kinds)); cut = n // 5
for name, a, e in (('test', 0, cut), ('calibration', cut, n)):
    with open(os.path.join(out, name + '.txt'), 'w', encoding='utf8') as f: f.write('\f'.join(k[i][:3500].replace('\f', '') for i in range(a, e) for k in kinds))
# Beginnings only: the first words of a text have outputs of their own size, and all that follows looks back at them. Conversations as the engine begins them, whole files of code, pages.
tools = '# Tools\n\nYou may call one or more functions to assist with the user query.\n\nYou are provided with function signatures within <tools></tools> XML tags:\n<tools>\n'
rules = ['', tools, 'あなたは親切で正確なアシスタントです。\n', 'You are a helpful assistant. Answer briefly.\n', '回答は日本語で、簡潔に書いてください。\n', '今日の日付は2026年12月27日です。\n']
files = [t for t in files if not t.endswith(tuple(src[:cut]))]  # nothing of the test
random.shuffle(files); asked = [t.split('\n')[0][:200] for t in ja[n:] + ja[cut:n]], [t.split('<|im_start|>user\n')[1][:300] for t in chat[cut:]]
def begin(i): r = rules[i % len(rules)]; return (f'<|im_start|>system\n{r}<|im_end|>\n' if r else '') + f'<|im_start|>user\n{asked[i % 2][i // 2 % len(asked[i % 2])]}<|im_end|>\n<|im_start|>assistant\n<think>\n'
starts = [t for i in range(165) for t in (begin(i), files[i], (ja, en)[i % 2][-1 - i // 2], files[-1 - i])]
with open(os.path.join(out, 'starts.txt'), 'w', encoding='utf8') as f: f.write('\f'.join(t[:1000].replace('\f', '') for t in starts))
print([len(k) for k in kinds], 'documents;', n, 'of each used,', cut, 'of them for the test')
