# Hard texts for tokenizers. cases(seed, n) -> list of bytes
import random, os
S = '/tmp/claude-0/s/353313142956/scratchpad'
def rd(p):
    try: return open(p, 'rb').read().decode('utf-8', 'ignore')
    except OSError: return ''
W = '/home/user/modelkaizo/.claude/worktrees/agent-a728deb572dee6164/'
REAL = [t for t in (rd(p) for p in [W+'README.md', S+'/ad/ja.txt', S+'/p2k.txt', S+'/p_code.txt', W+'engine/src/chat.cpp', W+'web/index.html', W+'engine/tests/tiny/make_tiny.py', S+'/ref/venv/lib/python3.13/site-packages/tqdm/std.py', S+'/lcpp/src/vendor/llama.cpp/models/ggml-vocab-gpt-2.gguf.inp', S+'/lcpp/src/vendor/llama.cpp/tests/test-tokenizer-random.py'] + [S+f'/ad/g{i}.txt' for i in range(1, 13)]) if t]
SPACES = [' ', '  ', '   ', '    ', '        ', '\t', '\t\t', '\n', '\n\n', '\n\n\n', '\r\n', '\r', '\r\n\r\n', '\u3000', '\u3000\u3000', '\xa0', '\u2003', '\u2009', '\u200a', '\u202f', '\u205f', '\u1680', '\x85', '\u2028', '\u2029', '\x0b', '\x0c', ' \n', '\n ', ' \n ', ' \t', '\u200b', '\u200c', '\u200d', '\u2060', '\ufeff', '\xad', '\u180e', '\u2581', '\u2581\u2581']
CONTR = [a + b for a in ("'", "\u2019") for b in ('s', 't', 're', 've', 'm', 'll', 'd', 'S', 'T', 'RE', 'Ve', 'M', 'lL', 'D', '\u017f', 'n', 'r', 'v', 'l', 'x', '')]
WORDS = ['Hello', 'world', 'the', 'The', 'THE', 'don', 'I', 'a', 'A', 'iPhone', 'JavaScript', 'XMLHttpRequest', 'getURLForID', 'snake_case_name', 'kebab-case', 'naïve', 'café', 'cafe\u0301', 'Straße', 'İstanbul', 'ǅungla', 'ŉ', 'ﬁn', 'Ω', 'Å', 'Москва', 'привет', 'ЁЖ', 'Ελλάδα', 'ΑΒΓ', 'שלום', 'שָׁלוֹם', 'مرحبا', 'مَرْحَبًا', 'नमस्ते', 'क्षत्रिय', 'বাংলা', 'தமிழ்', 'ไทย', 'ภาษาไทยที่นี่', 'ខ្មែរ', '한국어', '안녕하세요', '\u1112\u1161\u11ab', 'ㄱㄴㄷ', '中文', '繁體字', '你好世界', 'Tiếng', 'Việt', 'e\u0323\u0302', 'ⅫⅣ', '①②③', '½', '²', '٣٤٥', '१२३', '𝟙𝟚𝟛', '𝐀𝐛𝐜', 'ᏣᎳᎩ', 'ꮳꮃꭹ', 'Ⴀⴀაა', 'ՀայՀԱՅ', '𐐀𐐨', '🄰', 'ª', 'º', 'ʰ', 'ᴬᴮ', '\u0345', 'ₐ', 'Ⓐⓐ']
JA = ['日本語', 'こんにちは', 'カタカナ', 'ｶﾀｶﾅ', 'ｶﾞｷﾞｸﾞ', 'ﾊﾟﾋﾟ', 'は\u3099', 'か\u3099き\u3099', 'ウ\u3099', 'ハ\u309a', '\u309b\u309c', 'ー', '〜', '～', '・', '「', '」', '『', '』', '。', '、', '！', '？', '…', '……', '―', '々', '〆', '〇', 'ヶ', 'ヵ', 'ゝゞヽヾ', '〱〲', '\ufa19', '\ufa1e', '\ufa30', '\U0002f81a', '𠮷', '𠮟', '𩸽', '𪚥', '𫝆', '髙', '﨑', '邊', '邉', '葛\U000e0100', '辻\U000e0101', '\u8fbb\ufe00', '鬱', '麤', '龘', '㍻', '㍿', '㌔', '㊙', '㈱', '㍉', '①', 'Ａ', 'ａｂｃ', '１２３', '，', '．', '（笑）', '〒', '〽', '\u30a0', '\u30fb', '\u3040', '\U0001b000', 'です', 'ます', 'ました', 'の', 'は', 'を', 'に', 'が', 'と', 'で', '東京都', '株式会社', 'データ', 'システム', '\u4dbf', '\u9fff', '\u9fa5', '\u9fa6', '\u3400', '\U00020000', '\U0002a6df', '\u2e80', '\u2f00', '\uff9e', '\uff9f', '\uff70']
EMOJI = ['😀', '👍', '👍🏽', '👨\u200d👩\u200d👧\u200d👦', '🏳️\u200d🌈', '🇯🇵', '🇯🇵🇺🇸', '🇯', '❤️', '❤', '1️⃣', '#️⃣', '\ufe0f', '\ufe0e', '\u20e3', '🏴\U000e0067\U000e0062\U000e0065\U000e006e\U000e0067\U000e007f', '👩🏿\u200d💻', '🫠', '🫨', '🪿', '☺️', '™️', '©', '®', '✅', '🚀', '🎉', '🏿', '\u200d', '⚠️', '➡️', '\U0001fae9', '\U0001f6d8']
NUM = ['0', '1', '7', '10', '42', '123', '1234', '12345', '1234567890', '3.14', '1,000,000', '2026-12-26', '12:34:56', '0x1F', '1e-9', '99%', '$5', '¥1,200', '٠١٢', '１２３４', '四十二', '-1', '+81-3-1234-5678', '192.168.0.1', '000', '²³', '1/2', '½']
CODE = ['def f(x):\n    return x**2\n', 'int main() {\n\tprintf("%d\\n", 1);\n}\n', '#include <vector>\n', '// comment', '/* c */', '/// doc\n', '<!-- x -->', '<div class="a">', '</div>\n', '{"a": [1, 2.5, null]}', 'SELECT * FROM t WHERE a>=1;', 'fn main() -> Result<(), E> {', '=>', '->', '::', '!=', '===', '&&', '||', '<<=', '...', '..', '"""', "'''", '```python\n', '```\n', '# ', '## ', '- ', '* ', '| a | b |\n|---|---|\n', '\\n', '\\\\', '\\u3042', 'https://example.com/a?b=c&d=%20#e', 'a_b.c[0]', '$(foo)', '@decorator', 'std::vector<int>', '    ', '\t\t', ';\n', '){\n', '});\n\n', '//////', '/', '\n/', '//\n', '=====', '-----\n', '~~~', '%%', '^^', '``', '__init__', 'i++', '\x1b[0m', '\x00', '\x01\x02', '\x7f', '\x1f', 'R"(x)"', '<-', 'λ', '∀x∈ℝ', '∑', '≠', '→', '§', '¶', '±', '×', '÷', '°C', '€', '£', '─│┌', '█▓', '\ue000', '\uf8ff', '\ufffd', '\ufffe', '\uffff', '\U0010ffff', '\u0378', '\U000e0001']
CTRL = ['<|im_start|>', '<|im_end|>', '<|endoftext|>', '<think>', '</think>', '<tool_call>', '</tool_call>', '<|', '|>', '<|im_start', '<s>', '</s>', '<unk>', '<pad>', '[INST]', '[/INST]', '<<SYS>>', '<bos>', '<eos>', '<start_of_turn>', '<end_of_turn>', '<|user|>', '<|assistant|>', '<|end|>', '<|begin_of_text|>', '<|eot_id|>', '<|start_header_id|>', '<|reserved_special_token_0|>', '[gMASK]', '<sop>', '<|observation|>', '<｜User｜>', '<｜Assistant｜>', '<｜end▁of▁sentence｜>', '<0x0A>', '<0xE3>', '<unused0>', '<mask>', '<2mass>', '[@BOS@]', '<table>', '<h1>', '</code>', '<|fim_prefix|>', '<|vision_start|>', '<tool_response>', '<arg_key>', '<|extra_id_1|>', '|||EMAIL_ADDRESS|||', '|||IP_ADDRESS|||', '<seed:think>', '<seed:bos>', '<|tool|>', '<answer>', '<code>', '<unused_token_1>', '[PAD1]', '<|system|>', '[multimodal]', '<image_soft_token>']
PUNCT = list('!"#$%&\'()*+,-./:;<=>?@[\\]^_`{|}~') + ['‘', '’', '“', '”', '–', '—', '«', '»', '¿', '¡', '•', '†', '‰', '′', '″', '※', '〃', '〈', '〉', '【', '】', '〔', '〕', '［', '］', '｛', '｝', '＜', '＞', '＝', '＋', '－', '／', '＼', '｜', '＠', '＃', '＄', '％', '＆', '＊', '＿', '｀', '＾', '￥', '￠', '￤', '´', '¨', '¸', '˙', '˜']
POOLS = [(SPACES, 14), (CONTR, 5), (WORDS, 9), (JA, 12), (EMOJI, 4), (NUM, 5), (CODE, 8), (CTRL, 5), (PUNCT, 7)]
ALL = [x for p, k in POOLS for x in p]; WEIGHT = [k / len(p) for p, k in POOLS for x in p]
CHARS = sorted({c for x in ALL for c in x})
BLOCKS = [(0, 0x7f), (0x80, 0x24f), (0x250, 0x36f), (0x370, 0x5ff), (0x600, 0xdff), (0xe00, 0x11ff), (0x1200, 0x1fff), (0x2000, 0x2bff), (0x2c00, 0x33ff), (0x3400, 0x9fff), (0xa000, 0xd7ff), (0xe000, 0xffff), (0x10000, 0x1ffff), (0x20000, 0x323af), (0xe0000, 0xe01ef), (0, 0x10ffff)]
def rchar(r):
    while True:
        a, b = r.choice(BLOCKS); c = r.randint(a, b)
        if not 0xD800 <= c < 0xE000: return chr(c)
def cases(seed, n, invalid=True):
    r = random.Random(seed); out = []
    for _ in range(n):
        k = r.random()
        if k < 0.45: t = ''.join(r.choices(ALL, WEIGHT, k=r.choice((1, 2, 3, 4, 5, 6, 8, 12, 20))))
        elif k < 0.65: t = ''.join(r.choices(r.choices(CHARS, k=r.choice((2, 3, 5, 9, 30))), k=r.choice((2, 3, 5, 8, 13, 30))))
        elif k < 0.72: t = ''.join(rchar(r) for _ in range(r.choice((1, 2, 3, 6, 15))))
        elif k < 0.90: x = r.choice(REAL); a = r.randrange(len(x)); t = x[a:a + r.choice((5, 20, 60, 150))]
        else:
            x = r.choice(REAL); a = r.randrange(len(x)); t = list(x[a:a + r.choice((10, 40, 80))])
            for _ in range(r.choice((1, 2, 4))): t.insert(r.randint(0, len(t)), r.choices(ALL, WEIGHT)[0])
            t = ''.join(t)
        b = t.encode('utf-8', 'ignore')
        if invalid and r.random() < 0.05 and b:
            b = bytearray(b)
            for _ in range(r.choice((1, 1, 2, 5))):
                i = r.randrange(len(b) + 1)
                if r.random() < 0.5 and i < len(b): del b[i:i + r.choice((1, 1, 2, 3))]
                else: b[i:i] = r.choice((b'\x80', b'\xff', b'\xc0\x80', b'\xe3\x81', b'\xed\xa0\x80', b'\xf0\x9f\x98', b'\xf4\x90\x80\x80', b'\xe3', bytes([r.randrange(256)])))
                if not b: break
            b = bytes(b)
        out.append(b)
    return out
