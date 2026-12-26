# recall: finding what the model has forgotten in a very long conversation

## Aim
When a conversation outgrows the attention memory, passages of the kept text that bear on the new question go back to the model (`recall.{h,cpp}`, `ChatEngine::recall`; at most 768 tokens). Measure without the model how often the right one is found in conversations of 0.1 to 5M tokens; raise the hit rate; avoid useless passages; time and RAM per question (nearly) constant in the length (index on disk is fine, reading all text per question is not); no other models, standard library only. Report hit rate and time before/after for each length.

## Finished and measured: test material and the baseline
- `recall/tools/fetch.py DIR`: downloads the text (Aozora Bunko, Gutenberg, OpenAssistant dialogues; Python library from /usr/lib/python3.12) into DIR/corp (27MB, not handed over; needs DIR/raw/idx.zip from aozora.gr.jp/index_pages/list_person_all_extended_utf8.zip and DIR/raw/oasst.gz = oasst1 `2023-04-12_oasst_ready.trees.jsonl.gz`).
- `recall/tools/build.py 0.1|0.3|1|2|5 7`: builds conversations and 507 questions each from `facts/`. `dev` is for tuning, `test` has not been looked at or run with any version: keep it for the final report.
- Kinds: s same words, w other words, k other spelling, x other language, m several facts at once, a asked before without an answer, f/l first/latest value of something that changed, b about the books and code; n needs nothing, p task with pasted text, r fact is still in memory. For n, p, r every passage is useless.
- Baseline (old code, dev, `recall/baseline_dev.txt`; run on the shared machine at idle priority, once, so times are rough):

| length | found | s | w | k | m | n: useless passages | ms per question median / max |
|---|---|---|---|---|---|---|---|
| 0.1M | 56.3% | 100% | 4% | 72% | 31% | 100% of questions, 667 tokens | 15 / 35 |
| 0.3M | 54.8% | 100% | 2% | 68% | 31% | 100%, 653 | 35 / 68 |
| 1M | 49.2% | 95% | 2% | 56% | 31% | 100%, 725 | 85 / 159 |
| 2M | 47.7% | 95% | 0% | 50% | 31% | 100%, 739 | 183 / 373 |

  5M is missing (job stopped at the time limit; run it alone). So time grows in proportion to the length, "in other words" almost never works, and every greeting costs about 700 tokens of reading (about 7 s at 100 tokens/s, calculated).

## Half done: the patch. NEVER COMPILED, NEVER RUN. No result of the new code exists.
- `recall.cpp`: index file `memory.words` in the conversation's folder; segments of 262,144 tokens, each with sorted 32-bit word hashes, then 16-bit places (unit of 64 tokens + count). Looked up by guessing the position from the hash (2 reads per word and segment). A check value over 65 sampled tokens per segment notices changed conversations; the file is then rewritten from there. The unfinished last segment is scanned directly. Then the best 48 units are looked at in the text, the best few sentences chosen (64-128 tokens instead of 192).
- Terms: rough English stems and British/American spelling, parts of identifiers (parseLedger = parse_ledger), half/full width, katakana = hiragana, long vowel ignored, single kanji. `subject()` blanks question words. "first/latest" words decide between equal scores only. `for_terms` is shared with `condense` in web_search.cpp: run test_web_search and look at its passages.
- `Alike`: words close in meaning, given in by the caller; `chat.cpp` and the test pass `{}` so far.
- `engine/tests/test_recall.cpp` (+ CMake): facts in other spelling, damaged, cut and outdated index.
- To remove before the end: `P[16]`, `g_cand`, `g_dump` (tuning aids). The thresholds in P (relative 0.5, share of the question 0.3, absolute 3) are guesses.

## Decisions and why
- Close words come from the model's own embedding table (cosine of token rows), so no other model is needed. Looked at for Qwen4: physician-doctor 0.39, corridor-hallway 0.30, bike-bicycle 0.34, 歯科-dentist 0.21, 予約-reservation 0.25, defect-bug 0.31; it crosses languages. Useful from about 0.2. `near_q4.tsv.gz` has the 40 nearest for all words of the questions, and bench.cpp reads it. Whether it raises the hit rate is not measured.
- Weak spot: many Japanese words (値段, 会社, 転居) are not single tokens in Qwen4 and get no neighbours. Idea: add up the rows of their tokens.
- No table of kanji readings (なまえ = 名前) yet; see first how much is lost there.

## How to test
Scripts carry absolute paths of the old machine ($S/recall, worktree, model path): adjust. `go.sh NAME "0.1 1" dev [v KINDS]` compiles src/NAME (made by `snap.sh NAME`; src/old = `src_old`) and prints the table; v shows the misses. `SETS="4 0;4 0.8"` compares parameter sets (0-6 = P, 10/11 = range of the cosine). DUMP files are read by `ana.py`. bench needs only the tokenizer of a Qwen4 pack; ids_*.bin caches the tokens (delete after build.py). Unpack near_q4.tsv.gz next to conv_*.txt.

## Next steps
1. Compile, run test_recall, then job2.sh (0.1M and 1M, with and without close words), old code at 5M.
2. Set the thresholds from the dumps on dev: greetings and tasks must bring up nothing; perhaps relative to log(number of units).
3. If close words pay: `Model::alike(tokens)` over `ws->dir.embed` (248,320 rows, 286MB for Qwen4, estimated 0.3-0.5 s per question, constant; not measured), cosine limits for other models (near2.sh prints the spread; not run).
4. first/latest with many mentions; test split once; timing with `lock.sh alone`; tiny models, greedy ids on avx512/avx2; README (Japanese): how it works, new file, numbers.

## Did not work / faults elsewhere
Nothing rejected yet. No faults found in other parts. `engine/tests/writing/wq.cpp` in `writing.patch` (another helper) includes recall.h: check that it still compiles, because find_passages has two more parameters now. Waiting for the lock took most of the time: put everything into one job of under 170 s.
