# model-switch: many models, put in and used at once

## Aim
From the task: a models folder whose GGUF / .mkp files show up in the page by themselves (name, size, RAM, disk, rough speed, can it run); choosing one converts it in the background if needed and swaps the running model without a restart; everything belonging to the model is recognised by itself, with clear Japanese messages for bad files; the page also starts without a model, suggests some by RAM and downloads only on a click; the published page may do none of this unless the owner allows it. Interim report when parts 1 and 2 work, then the rest.

## State: ALL OF THE CODE IS WRITTEN, NOTHING HAS BEEN COMPILED OR RUN
My builds waited in the queue for the whole time (the first job was still waiting when I had to stop). Only `node --check` on web/models.js and tools/share/agent.mjs has passed. Expect compile errors first, then real faults. No measurements of any kind exist; the figures below marked "guess" are guesses.

## Patch and base
Base is commit 542613c of "features" (worktree-agent-a47161bef15536898). I also needed two pieces that were not committed or final:
- "convert" (worktree-agent-a30bd68c0b3a8dc11): the state of its worktree at 09:06, uncommitted, untested by me: write_pack(paths, out, PackOptions), pack_need, ModelError, gguf_parts.
- "easy-start" (worktree-agent-a0b613ef4b93a883a): 32cec6d "wip: start": hub.*, start.*, utf8(), open_browser. Its last commit is 7a486ee; it says engine/ there equals 32cec6d and has only passed syntax checks, never been linked or run. What we agreed is also in easy-start.md; its successor on the machine "platform" names the final commits.
model-switch.patch holds only my changes, made against 542613c + those two. model-switch/series/0001..0005 applied to 542613c with `git am` gives exactly my tree; 0002 (convert) and 0003 (start) are other people's work and only there so that it can be rebuilt. Take their final versions instead, then apply model-switch.patch. Conflicts are likely in chat.cpp/.h, main.cpp, hub.cpp convert(), start.cpp, CMakeLists.txt.

## What is written
- chat.*: `Model&` became a shared_ptr that may be null. `use(options)` places a wish, `stay()` takes it back; work() carries it out between two answers (`change`): saves, closes, drops everything of the old model, waits until nobody holds it, trims the heap, opens the new one, reopens the old one if that fails, then calls `told(path, exception_ptr)`. Questions wait in the queue meanwhile. chat.json gets `model: {name, mark}`, every reply `model`. Another mark: saved states are deleted and the text is read anew. `.need-<mark>`, `.start-<mark>-<hash>`. top_p, top_k and temperature default to `sampling.*` of the pack.
- weight_store: `mark_of(File)`, `WeightStore::mark()` (same formula as "saving" uses); too little RAM throws ModelError::NoRam (new kind).
- system_load: Monitor takes a function for the facts, budget among them.
- models.*: scan, inspection (cached by size and time), needs, speed guess, one background job (download, convert, load), deletion, Japanese texts (`explain`), notes in `<folder>/.modelkaizo.json`.
- server: GET/POST /api/models, /models.js. main: `serve [MODEL] [--models DIR]`; `start` opens the page at once. start.*: console questions only without a desktop (has_desktop); remember_model(path, folder).
- web/models.js (panel, guide without a model, "made with another model" line), few hooks in index.html; thinking() rebuilds its choices, since the kinds now change while the page is open.
- tools/share/agent.mjs: /api/models and /models.js are not passed on unless SHARE_MODELS=1. README section.
- engine/tests/models/run.py: written together with the code, never run.

## Decisions and why
- Always convert: "convert" has no plan for running from GGUF.
- The old model goes before the new one is opened: two would need the RAM of both.
- The conversion rests while an answer is written. It uses the default piece size, because the size is part of what identifies a .part.
- "中断" keeps .part and partial downloads, both can be continued or deleted from the list. `only_copy` parts are never deleted.
- delete_source is only used when space is short and after its own question in the page ("convert" asked for that).
- Downloads made by the page: the GGUF is deleted after converting (except the n-gram file), as in the launcher. Files the user put there stay.
- Chats stay in <models folder>/chats for `start`, whichever model is chosen.
- RAM: 60% of the PC, at most 18 GiB; raised up to 80% only if a model needs it; never above a given --ram.

## Guesses that need checking
- `besides()` (400 MiB + index per block layer), the 25 GB/s and 2 GB/s in the speed guess, 0.35*(1-held)^2 for missing experts, and the needs written into hints() (typed in from general knowledge of the models, not computed). Compare with real loads: `needs at least` messages and measured speeds.
- hints(): sizes, commits and SHA-256 of the four Qwen3 files were read from the hub's API today; kQwen4 is from easy-start. The descriptions are mine.

## How to test
1. Build; test_system_load, test_pack, test_chat_format, tiny/run.py, start/run.py (without DISPLAY it should still see the console questions), models/run.py PROGRAM (needs numpy and gguf).
2. Small models (Qwen3-0.6B, granite 1b a400m MoE, qwen2.5-0.5b; --ram 2): 20 switches to and fro with threads, /proc/PID/fd and RSS; cancel a conversion half way (tiny ones are too quick), continue it, answer while converting.
3. Browser at 1280 and 390 px: no model, list, job, trouble, confirm dialogs, other-model line. The sidebar row now holds name + モデル + 負荷 in 276 px, not looked at yet.
4. Greedy ids of 100 tokens before/after at 5 GB on avx512 and avx2, which nothing here should change.

## Not done
- Interim report (nothing works provably yet). Windows never compiled (being_written, has_desktop, low_priority, trim_memory have Windows versions). start/run.py on Windows, where has_desktop() is always true, must be adapted (easy-start asked for that). Sampler: min_p and penalties are ignored. `images` in the status is still constant false.
- Replace budget() by ram_budget()/ram_ready() of "autotune" once merged; its work() loop calls m_.make_room(), which becomes m_-> and needs a model to be there. "saving" (c8db1c4) changes open()/begin(): keep its TurnLog, drop my deletion of states there.

## Faults seen in other parts
- index.html (features): thinking() replaced the choices for good when a model only has on/off; fixed in my patch.
- hub.cpp convert() (easy-start) calls the old write_pack, and main.cpp has two things named Progress once convert and start meet. I resolved both while joining them (hub.cpp convert() with PackOptions, `Meter` in main.cpp): this is in series/0003, NOT in model-switch.patch, so do it again when joining their final versions.
