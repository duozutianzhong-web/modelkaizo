# sanitize: memory errors, undefined behaviour, data races, damaged input

## Aim
Find and fix memory errors, undefined behaviour and races (ASan+UBSan, then TSan) with the unit tests, the tiny models and the server under load; fuzz every parser of untrusted input (json, gguf, pack, HTTP, web_search parse/condense, tokenizer, state and kv files, chat.json). Prove each finding, small fix, cheap test, one commit per fault.

## State
Branch worktree-agent-ab02d56cf9422cb49, ONE commit "wip" (e4d7f52) on 68898f6; the same as sanitize.patch. **It has not been compiled since the rebase onto 68898f6.** Conflicts in chat.cpp, server.cpp, web_search.cpp and run.py were resolved by hand (upstream's version taken, my changes put in again). Nothing of it is merged.

Tested only BEFORE that rebase, on the older base:
- ASan+UBSan: test_chat_format, test_async_read 3, test_web_search, test_system_load, test_kernels pass without a report.
- ASan: run.py part 1/6 (llama, deepseek2): all instruction sets, selftest, damaged files, chat with a cut-off memory.kv.
- ASan server with gemma3, 50 s, 8 threads: alive, no report. But that version of stress.py mostly asked for conversations that did not exist (8497 "no such conversation"), so it proves little about answering. It has been corrected since and not run again.
- Fuzzing 45 s each, no crash: json 114371 runs, web 64417, http 86028, condense 7357, format 43593. tok stopped on my own round-trip check, not on a memory error (broken UTF-8 followed by a space becomes a visible blank mark); check relaxed, not run again.
- eval with saved state under ASan: gemma3, llama, deepseek2, glm5-next, qwen4-float, qwen4-mixed.

Never run: TSan (nothing at all, so no statement about races), fuzzing of gguf/pack/state/chat/send, prove.py old against new, run.py parts 2-6 under ASan, release build, greedy comparison on the big model, Windows.

## What the patch changes (planned commits)
1. json.cpp: numbers with from_chars; NaN, Infinity, hex, 1e999 refused (were accepted as options).
2. chat.cpp: chat.json without a "messages" array gives a message. PROVEN on the old binary: a chat.json of `{}` and GET /api/chats ended the server. Look at list() of 68898f6 for whether that still happens without the patch. Also source numbers and seed clamped before the cast.
3. chat.cpp open(): tokens of a saved state must be in the vocabulary; nothing of a refused state stays behind.
4. web_search.cpp condense(): string_view instead of erase (quadratic for long lines). My plain() is gone, upstream's is linear too.
5. tokenizer.cpp: scores sized to the vocabulary, byte tokens as uint8_t; separately, the quadratic DeepSeek rule.
6. server.cpp: receive timeout next to upstream's send timeout, pause when accept fails, failed thread creation caught.
7. pack.h/.cpp count(), check(), check_places(); check_shapes() in qwen4, glm5, transformer; open_model, weight_store: damaged packs give a message.
8. gguf.cpp: limits for counts, dimensions, alignment and offsets without overflow; write_pack limits.
9. qwen4.cpp linear(): the stride of the beta/alpha rows is `L.ba.nr`. FOUND BY ASAN: heap overflow of up to 8 floats when 2*heads is not a multiple of 16 (tiny qwen4). The real model has 64 rows and was not affected.
10. transformer.cpp: gate buffer sized for whole groups (decode_group wrote past it).
11. state_file.h, block_memory.cpp, kv_store.h, qwen4_state.cpp, glm5.cpp, transformer.cpp: damaged or cut-off state files.
12. layers.cpp best(): a message when the results are not numbers.
13. search_need.cpp: missing "weights".
14. run.py: damaged(), and a cut-off memory.kv in chat(); test_web_search.cpp: odd JSON numbers.
Except where it says proven or found, these come from reading the code; the proof is still to be made (prove.py).

## Decisions
- Checks happen once when a file is opened, nothing in the work per token, so results must stay bit-identical. To be confirmed with the greedy comparison.
- Dropped because upstream has solved it: status() without try_lock, removing old state files in answer(), plain(). Also dropped: the durable write of chat.json (sync before rename); it could not be proven here.
- The sanitizer copy of the sources (sync.sh) gives allocations their exact size; otherwise rounding up to pages hides overruns.

## How to test (scripts in sanitize/)
Paths at the top of the scripts point to the old machine: S (scratchpad/sanitize), W (worktree), ../ref/venv (python with numpy and gguf), ../lock.sh. Change them first.
1. sync.sh; step-asan.sh (asan/); step-fuzz.sh (own coverage loop, as there is no libFuzzer: cov.c and fuzz.cpp). fuzz.cpp has been adapted to upstream's new ask()/work() and NOT compiled yet.
2. tiny/ (not included, 50 MB): engine/tests/tiny/make_tiny.py ARCH FILE.gguf, then `modelkaizo pack`; qwen4-float and qwen4-mixed with make_tiny_qwen4.py (needs blocks.py; both written by another helper). tiny/ids.txt: the numbers "prompt" of the known results of run.py.
3. Seeds: seeds/ is complete for text and written by hand, nothing recorded. state-*: step-seeds.sh makes those of qwen4, the others the same way with their model. g-llama (912288 bytes): made from the tiny llama.gguf; use that file. The target "format" used chat templates of published models, which are not included: any *.jinja will do. For web results make up answers like seeds/web1.
4. tasks/ holds the commands that were waiting, in order. The byte ranges in the 30-35 tasks belong to my tiny files: dir.py prints those of a pack.
5. serve.sh BUILD MODEL SECONDS THREADS; for TSan build2.sh tsan modelkaizo test_async_read, with and without MK_NO_URING=1.
6. prove.py PROGRAM VARIANTS under `ulimit -v 6000000`, with a build of 68898f6 and one with the patch.

## What did not work
- clang here has no compiler-rt, so no libFuzzer. One 170 s turn at a time in the shared queue meant waits of 20 minutes; worker.sh/turn1.sh put several tasks into one turn.

## Next steps
Compile; ASan again (unit, serve, tiny 1-6, fuzz); TSan; prove.py; read answer.cpp and the queue in chat.cpp for races (only skimmed so far); split into commits (pick.py stages chosen hunks); release build, all tests, greedy ids of 100 tokens for a text and a code prompt on avx512 and avx2.

## Seen in other parts, not changed
- A request body may be 64 MB, and its JSON takes many times that in memory.
- Windows: strftime with "%-d" from chat templates is not known there.
- from_chars refuses numbers too small for a double (1e-400), which strtod took as 0.
