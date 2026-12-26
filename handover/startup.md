# startup: time to the page, time to the first word

**State: code written, never compiled and never run.** The builds waited for the lock from 07:51 until the handover at 08:02. No timing of my own exists.
Nothing is committed. `startup.patch` applies to c6ecc7b (claude/gifted-cerf-1ux70l).

## What is known
From older logs ($S/ad/*.txt, `eval`, avx512), not measured by me: the model is loaded in 1.3-1.5 s, with 2.13 GB of always-needed weights and
5.4 or 8.4 GB of expert places. At about 2 GB/s the weights alone take about 1 s, so loading leaves little to gain: at most about 0.3-0.4 s on this SSD.

From recorded traces (`startup-pop.py`; $S/tr_code.bin, $S/tr_ja.bin, one conversation each, 40 layers):
a first question of only 44 tokens needs about 3250 different experts = 4.3 GB (1.33 MB each), which is about 2 s of pure reading.
Share of them that would already be in RAM if the most used experts of the OTHER trace had been read before:

| places (about) | 1730 (5 GB, my estimate) | 3000 | 4500 | 6500 |
|---|---|---|---|---|
| ja -> code | 21% | 37% | 56% | 81% |
| code -> ja | 16% | 33% | 51% | 75% |

So filling the cache should save about 0.3-0.4 s of reading at 5 GB, and 1.1-1.6 s with 4500-6500 places. This is an estimate from two traces, not a
timing. With statistics of the same conversation it is 31-36% at 5 GB, but that is too good: the trace contains the question itself.

## Design in startup.patch
1. **Page at once** (server, main, web/index.html): `serve(port, open)` binds first, answers on a thread of its own and loads the model on the main thread. Until then
   `/` works, `/api/status` says `busy` and `loading`, and every other request waits for a shared_future. The page says that the model is loading and that questions can be sent already.
   A port in use is now reported before loading; a loading error ends the program as before.
2. **Experts of the last run** (weight_store, chat): after each answer `save_uses()` writes the usage statistics of all experts to `DIR/.experts` (84 KB, with the size of the
   model file as a check). The next start loads them, so eviction also goes on as before, and `fill()` reads the most useful experts, 16 at a time (21 MB, about 10 ms), only into places
   that are empty: nothing is evicted, and the memory is part of the budget already.
3. **Giving way** (chat): `take()` replaces the locking in `send` and `remove`. `preparing_` MUST = reading the search instructions, a question waits as today; MAY = filling, which ends after
   the current 16 reads. While filling, status does not say busy.

Only what is in the cache changes, so the output should be identical. That has not been tested.

## To check in the patch
- `save_uses()` runs inside the try of `send()`: if it fails (disk full), an answer that is already saved is reported as an error. It should only print a message.
- The list of conversations appears only after loading; `list()` and `read()` need no model and could answer before.
- Another helper is probably changing send/server so that answers go on after a reload: expect conflicts in chat.cpp, server.cpp and web/index.html.
- tools/share/live.sh waits only for `/api/status`, which now answers before the model is loaded. By reading it that is fine, as questions wait.

## Not done, by expected gain
1. Measure (below), then decide. The parts of the first question are unknown: opening, reading, the two questions of SearchNeed, the first word.
2. **One pass less for every question with search on**, not only the first: run prompt + first question of SearchNeed together (its tokens are <= 16 = kUndo), take the logits of both places,
   then accept only the prompt. Needs a test that ids stay identical.
3. Open ahead: `begin()` copies about 42 MB of memory.kv and loads a 90 MB state, and what follows up to the question (date, template) is known. Create the next conversation ahead and let
   `create()` return it; or open a conversation when the page shows it (GET /api/chats/ID). There is room for only one open conversation in the budget. Unused ones must be deleted (45 MB and more each).
4. Load in parallel: queue the weights through `io_` in 4 MB pieces while other threads take the memory (`init_cache` first, its touching in the background). The ring holds 256 reads and
   `read()` spins when it is full, so start the touching first.
5. Which statistics to save: `worth()` remembers about 8 and 128 tokens. Counts over many conversations may suit a new topic better; compare on traces of several topics.
Weighed and left out: answering before all always-needed weights are there (about 1 s, less than typing a question takes).

## Tools
- `startup-profile.patch` (on 9aa5204, `patch -p1` in the root; also never compiled): prints a time mark after each part of the start and of a question, with experts read; MK_TR=FILE records the experts of each pass (int16 layer, count, ids; 0 0 = mark).
- `startup-prof1.sh`: four starts at 5 GB on port 8210: new chat with search, new chat without, an old chat, new chat with search. Needs `say.py`, `ready.py` (here with the prefix startup-) and the profile build in $S/startup; it links $S/chats/.start-*, so
  the search instructions are not read again. Run: `$S/run_model.sh 170 ./prof1.sh > prof1.out 2>&1`.
- Before merging: all tests of BRIEF.md, 100 greedy ids for text and code at 5 GB on avx512 and avx2, start with and without `.experts`, a question during loading and during filling, peak RSS, Windows build.
