# Writing quality with the same weights: state at handover (2026-12-26, 08:05 UTC)

**Nothing was measured with the big model yet.** The queue never reached the first run, so there are no old/new numbers, no default was changed and nothing is committed. Finished: the comparison of settings, the check of the sampler, the task set with automatic scoring, and tools for the runs.

## Settings: ours against the maker's
Source: https://huggingface.co/Qwen/Qwen4-35B-A3B, "Best Practices" (read in the raw README, lines 116-117 and 257-260). `generation_config.json` and the GGUF header carry the thinking values.

| | temperature | top_p | top_k | presence penalty |
|---|---|---|---|---|
| maker, thinking | 1.0 | 0.95 | 20 | 0 |
| maker, not thinking | 0.7 | **0.80** | 20 | **1.5** |
| our page (sends only the temperature, for every thinking level) | 0.7 | 0.95 | 20 | none |
| chat.cpp when nothing is sent | 1.0 | 0.95 | 20 | none |

- The page starts with thinking "off", so users normally run at top_p 0.95 instead of 0.80. That lets more unlikely tokens through; it is a *candidate* cause of the stray English words, not a shown one.
- With thinking on, the page's 0.7 is below the maker's 1.0.
- The maker warns that a higher presence penalty "may occasionally result in language mixing". Measure 1.5 before copying it. The engine has no presence penalty; it would need a field in `Sampling` and has to be applied to the guesses too, or fewer of them will be right.
- The maker says nothing about system texts and uses "high" as the default level. The page of the uncensored GGUF (https://huggingface.co/SC117/Qwen4-35B-A3B-abliterated-UD-GGUF) gives no sampling advice.

## Sampler: correct
Order: temperature, top_k, top_p including the token that crosses the limit (by reading: the order of transformers; at 1.0 the order makes no difference). `dt.cpp` runs the real `draw()` 2 million times for each of 4 settings x 2 ways of seeding: frequencies of tokens and of neighbouring pairs fit the exact distribution, and nothing outside the allowed set was drawn. Guesses cannot change the choice (by reading).

## Layout: correct as far as read
Effort line, question, `<think></think>` match the chat template. But the search switch is on by default in the page, and then a long note of English function texts mixed with Japanese precedes the first question. That is a second candidate for English in the answers and for "The user is asking"; `first.jsonl` tests it.

## Engine against llama.cpp: open, the most important question
Only old recordings of greedy output were compared (same GGUF, thinking off; `p_ja.txt`, `p_code.txt`):

| prompt | llama.cpp recording | first tokens equal to ours |
|---|---|---|
| code | with DFlash2 (`ref_code.json`) | 94 |
| code | with MTP (`refm_code.json`) | 3 |
| Japanese | with MTP (`refm_ja.json`) | 20 |

The two llama.cpp recordings also differ from each other after 3 tokens, so an early difference proves neither an error nor its absence: logits must be compared. Commit 1d56220 states that the distributions match "as closely as input quantisation allows"; I did not find the numbers behind it, nor whether Japanese chat text was covered.

## Next steps
1. `first.jsonl` (80 prompts, no generation): probability of an English or "The user" beginning for no note, two short instructions and the search note.
2. `run1.jsonl` (24 tasks, page settings) -> `score.py`, `rb.py`. `rb.py` computes from the recorded 64 best logits how often each of 12 settings would produce a foreign word or character. This is far less noisy than sampling again, but only exact along the recorded texts, so confirm the best one or two settings by generating.
3. Feed the token sequences of 3-4 of those answers, including any with stray words, to `refcmp` and compare the logits with the recorded ones. If llama.cpp gives the stray words the same probability, they come from the weights and settings; if not, look for the engine error first.
4. Generate with settings M (maker) and C (maker without penalty) from `cases.py`, same seeds; then thinking low/high at 0.7 against 1.0 on about 6 tasks.
5. If the numbers support it: in `ChatEngine::send` make the defaults depend on `think` (1.0/0.95, otherwise 0.7/0.80). top_p takes effect at once, as the page does not send it. The temperature only once the page (helper "features") stops sending 0.7 for thinking levels.

## Commands (apply writing.patch; files are in engine/tests/writing, not meant to be merged)
    ./build.sh SRC LIBMK [LLAMA]                            # wq, dt, and refcmp if LLAMA is given
    ./wq model.mkp 5 135 run1.jsonl a.out                   # RAM GB, seconds; continues where it stopped
    python3 score.py [-v] a.out ; GGUF=moe.gguf python3 rb.py a.out
    ./refcmp moe.gguf seqs.txt out.txt                      # line: "nprompt id id ..." (prompt + ids from a.out); ngram.gguf as second split file next to it

- **`wq.cpp` and `build.sh` have never been compiled or run as a whole**; expect small fixes. `refcmp` compiled but never ran. `rb.py` has not seen real data. `score.py` accepts correct solutions of the 5 program tasks and finds the reported words in a sample sentence.
- `score.py` runs programs written by the model, with limits on time and memory but no sandbox.
- `wq` does not count guesses of the same step for the penalty, so its speed with a penalty is a lower bound.
- llama.cpp needs `tokenizer.ggml.pre=qwen35` (set in refcmp) and took 45 s to load; 3362 tokens took 368 s here.
- Invented details are only covered by "numbers not in the source" for the 4 summaries. The prompts behind the reported faults were not available; ask for them.
