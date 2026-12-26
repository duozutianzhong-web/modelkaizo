# tokenizers

**Aim.** `engine/src/tokenizer.{h,cpp}` must give the ids of the official tokenizers for every supported family on any text (at least a million random cases per family, Qwen4 first), be linear and fast on 10MB, and never cut a character while streaming. Fix every difference, add small regression tests.

**State.** One wip commit on top of 68898f6: `tokenizers.patch` (`git apply`). Split or reword it before it is merged. Tools: `tokenizers/`.

## What changed
- New `unicode.{h,cpp}`: kinds of characters, UTF-8, NFC, `Utf8Stream` (moved here). `unicode_tables.h` regenerated for Unicode 16 by `gentab.py` (needs UnicodeData.txt and CompositionExclusions.txt 16.0.0 from unicode.org).
- `tokenizer.*` rewritten: rules are a list of steps (`set_rule`, `match`, `split`) written from the official tokenizer.json files; merging with a heap in flat buffers, repeated pieces copied; SentencePiece by rank and by likelihood (Viterbi, when scores are fractional). `space_first()` was unused and is gone; `bytes()` returns a string_view.
- Old faults found: no NFC for Qwen2/3/3.5, OLMo, Seed; marks and cased words in Tekken/GPT-4o; digits first for StarCoder/SmolLM; DeepSeek-V3 kana/kanji; Falcon 3 rule; Seed-OSS, DeepSeek-V2-Lite and deepseek-coder rules missing although the README names the first two; Unigram models (Sarashina, llm-jp) merged by rank.

## Measured
All on 20,000 random texts per family, NOT yet a million:

| families | differ |
|---|---|
| qwen4 (tiktoken), llama3, glm53, nemo, dsv3, dsv2, dscoder, phi4mini, granite31, granite4 | 0 |
| gemma2, llama2 against sentencepiece; llama2 against tokenizer.json | 0 |
| qwen3, qwen36 | 1 each: order of the marks U+0616 U+08D3 (open, below) |
| gemma2, gemma3 against tokenizer.json | 28 each: a literal U+2581 next to spaces; sentencepiece agrees with us (gemma2 checked), so left |
| phi3 | 82: text after `</s>`; changed since, not run again |

`test_tokenizer` passed. `Utf8Stream`: 1,440,000 broken texts in random portions equal Python's `replace`, no cut character.

Speed with the Qwen4 vocabulary, 10MB, best of 3 in ONE run, under `lock.sh shared` on a busy machine, so rough; ids of the old and new code are equal in all seven:

| text | old | new |
|---|---|---|
| English | 514 ms | 252 ms |
| Japanese | 1428 ms | 1107 ms |
| code | 487 ms | 164 ms |
| mixed | 985 ms | 721 ms |
| one line | 425 ms | 152 ms |
| random Unicode | 1101 ms | 783 ms |
| one word of 10M letters | 6266 ms | 4853 ms |

Start 387 → 129 ms. The new run was cut off by its time limit after these; repeated characters (`all-*`) and kanji have no new value.

## Written after those runs, NOT tested
It compiles, nothing more:
1. `character_` (start from whole characters whose bytes surely join first; the reasoning is in the comment in `init()`) and `joins_` (bitmap of pairs that can merge). Meant for Japanese speed. The tests above ran without `character_`. If a comparison fails, suspect this first; removing it is safe.
2. The missing-byte exception is gone (SmolLM2 lacks some control bytes and could not be loaded). SmolLM2 and OLMoE have not been compared.
3. The SentencePiece prefix space is now put before every stretch between added tokens (Phi-3's tokenizer.json does so), not only the first.

Never compared with a real vocabulary: smollm2, olmoe, internlm2, ernie, yi, mistral03, sarashina, llmjp, seed, falcon3, minicpm5, hunyuan, ministral3, gemma3 with sentencepiece. Rules without any vocabulary test are listed in `set_rule`; command-r, mpt and exaone are assumed (repositories closed). Minerva really uses NFKC and a prefix space, which we do not do. The full build, the other unit tests, the tiny models and the greedy ids at 5GB (avx2, avx512) have not been run.

## Decisions
- Invalid UTF-8 becomes U+FFFD as in Python before encoding.
- Control tokens in text stay text, so references run with `encode_special_tokens=True`; the GGUF's token type decides what is a control token.
- GGUFs call Granite's tokenizer `refact`; it gets the plain GPT-2 rule from its tokenizer.json, not llama.cpp's digits-first rule (they differ on "  1").
- unsloth's Mistral-Small-3.2 tokenizer.json has Llama 3's pattern; Nemo's is the reference for Tekken.

## How to test
The scripts have the old scratch path at the top: replace `/tmp/claude-0/s/353313142956/scratchpad` and the worktree path. Needed: tokenizers, transformers, gguf, numpy; tiktoken, sentencepiece, protobuf in `$T/py`; a llama.cpp checkout for `get.sh`; Qwen4's `tiktoken.model` and a Qwen4 `model.mkp`.
- `getall.sh list1` downloads tokenizer files into `$T/dat` (Hugging Face answers 429 at times; it waits once). dsv2, dscoder, llmjp: `fromjson.py SRC DAT NAME RULE`; internlm2: `fromspm.py`.
- `build.sh` builds `tk`. `fuzz.py 20000 12 qwen4 qwen3 gemma2:spm ...` compares and shortens what differs. For the million: families one per line in `$T/todo`, `mkdir $T/full`, then `full.sh` repeatedly (never run so far).
- `texts.py` + `tk time MODEL FILES` for speed (three text files in `$T/txt`: en, ja0, code). `mktest.py` prints the cases of `test_tokenizer.cpp`.
- The old code for comparison: `git show 7a029cb:engine/src/tokenizer.cpp` and `.h`, `unicode_tables.h`.

## Next steps
1. Build, `test_tokenizer`, 20,000 of every family, then a million of each.
2. Run `uni.py` (never finished within 170 s; NFC part now comes first): which Unicode version do the references use? The NFC of the tokenizers library seems older than Unicode 11, which would explain the difference in Qwen3. If so, limit `kParts` and `kOrder` in `gentab.py` by DerivedAge.txt.
3. Speed again, alone, alternating old and new, including `all-*`; then Gemma and Llama 2 vocabularies, whose speed was never measured.
4. The brief's tests, greedy ids, final commits.

## Seen in other parts (not touched)
- `chat_format`: Qwen4's official encoding (encoding_qwen4.py in its repository) tokenizes layout and content separately; `ChatWriter` joins neighbouring plain text. Ids differ when content starts with white space, and for tool results ending in punctuation (".\n" becomes one token).
- Phi-3 and Phi-4-mini swallow white space after their special tokens (`rstrip`); we do not. GGUFs do not record it.
