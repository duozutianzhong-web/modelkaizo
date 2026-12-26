import sys, json, lzma; T = '/tmp/claude-0/s/353313142956/scratchpad/tokenizers'; sys.path.insert(0, T + '/py')
from tokenizers import Tokenizer, pre_tokenizers, normalizers, Regex
QWEN4 = r"(?i:'s|'t|'re|'ve|'m|'ll|'d)|[^\r\n\p{L}\p{N}]?[\p{L}\p{M}]+|\p{N}| ?[^\s\p{L}\p{M}\p{N}]+[\r\n]*|\s*[\r\n]+|\s+(?!\S)|\s+"
RULES = [('qwen4', None), ('qwen35', 'qwen36'), ('qwen2', 'qwen3'), ('llama-bpe', 'llama3'), ('tekken', 'nemo'), ('gpt-4o', 'phi4mini'), ('seed-coder', 'seed'), ('minicpm5', 'minicpm5'), ('gpt-2', 'granite31'), ('olmo', 'olmoe'), ('smollm', 'smollm2'), ('falcon3', 'falcon3'), ('deepseek-v3', 'dsv3'), ('deepseek-llm', 'dsv2'), ('deepseek-coder', 'dscoder')]
TEXTS = ["I'M it's DON'T 'll he'ſ ''s x'sy", "a  b \n c\n\n  d \t\r\n\u3000\u3000e   ", "x 12345  67 ٣٤٥½ v2.0", "getURLForID ABc Éa ǅx A\u0345B \u0301C o\u0301K's", "か\u3099き ア・イ漢字ー、 。です㌔ｶﾞ", "!!\u0301a --\r\n //\n/ #tag $$$ (x) ¿é", "\x01\x01a\u200b\u200b! 👍🏽\u200d👩 \ufe0f1"]
BACK = {}; k = 256
for b in range(256):
    if 33 <= b <= 126 or 161 <= b <= 172 or b >= 174: BACK[chr(b)] = b
    else: BACK[chr(k)] = b; k += 1
def lit(b):
    if isinstance(b, str): b = b.encode()
    try: return lit_(b.decode())
    except UnicodeDecodeError: pass
    r = ''
    for part in b.split(b'|'):
        r += '|' if r else ''
        try: r += lit_(part.decode())[1:-1]
        except UnicodeDecodeError: r += ''.join(chr(c) if 32 <= c < 127 else '\\%03o' % c for c in part)
    return '"' + r + '"'
lit_ = lambda s: '"' + ''.join(c if c.isprintable() and c not in '"\\' and not (0x300 <= ord(c) < 0x370 or c in '\u3099\ufe0f') else {'\n': '\\n', '\r': '\\r', '\t': '\\t', '"': '\\"', '\\': '\\\\'}.get(c) or ('\\u%04x' % ord(c) if ord(c) >= 0xa0 else '\\%03o' % ord(c)) for c in s) + '"'
for t in TEXTS:
    by = {}
    for rule, fam in RULES:
        if fam is None: pre, norm = pre_tokenizers.Split(Regex(QWEN4), 'isolated'), None
        else:
            j = json.load(lzma.open(f'{T}/dat/{fam}.json.xz')); j['model']['merges'] = []; keep = dict(list(j['model']['vocab'].items())[:3]) if fam else {}; j['model']['vocab'] = keep; j['added_tokens'] = []; j['post_processor'] = None; j['model']['unk_token'] = None; k = Tokenizer.from_str(json.dumps(j)); pre, norm = k.pre_tokenizer, k.normalizer
        s = norm.normalize_str(t) if norm else t; by.setdefault(b'|'.join(x.encode() if fam is None else bytes(BACK[c] for c in x) for x, _ in pre.pre_tokenize_str(s)), []).append(rule)
    print('        {' + lit(t) + ', {'); print(',\n'.join('            {{%s}, %s}' % (', '.join('"%s"' % r for r in rs), lit(p)) for p, rs in by.items()) + '}},')
