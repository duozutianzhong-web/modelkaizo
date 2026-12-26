# More tokens per pass without changing the output: what is new for this engine (2026-12-26)

Nothing was built and no model was run. **[M]** = from recordings and logs already in the scratchpad; **[S]** = my simulation (scripts in `research-decoding/`); **[A]** = assumed. Papers were read as abstract or text; their gains are on GPUs.

## Where the engine stands
- 12GB, text [M: mean of `ad/r3`-`r12`]: 1.84 tokens kept of 2.41 computed per pass (0.57 lost), pass 94 ms + 1.75 guesses at 4.3 ms = 56 ms/token.
- Pass time without SSD waits [M: fit over 12 generations and their 36-44-token prompts, +-10%]: **75 ms + 11 ms per further token**. Fits on generation alone give 5 to 24 ms, so the slope is poorly known and should be measured first.
- **Ceiling:** 16 tokens per pass, all right, would cost (75 + 15x11)/16 = 15 ms/token if copied, 19 ms if drafted by the look-ahead block: 53-67 tok/s. Better guessing alone cannot reach 100 tok/s; the 75 ms has to shrink.
- Already here under another name: noise shared by guess and check ([Zero Entropy](https://arxiv.org/abs/2612.25280), [DICE](https://arxiv.org/abs/2611.27891)), lookup with drafted words ([DraftBridge](https://arxiv.org/abs/2612.23924)), stopping by marginal gain.

## 1. Longer passes while copying
**Source:** [Cursor's speculative edits](https://cursor.com/blog/instant-apply), [BlazEdit](https://huggingface.co/blog/ganler/blazedit), [EfficientEdit](https://arxiv.org/abs/2506.02780).
**Mechanism:** when a long match is reliable (a file rewritten with small changes), check up to about 48-64 copied tokens in one pass. Today `kUndo = 16` stops at 15.
**Gain:** about **1.15x on whole-file rewrites** (quartiles 1.07-1.21); none on ordinary text, and slightly slower (2-3%) on the one real edit prompt. [S]: 152 file rewrites from this repository's history, with regex tokens instead of the real tokenizer, 87% look-ahead hits [A] and the fitted cost: 17.7 -> 15.4 ms/token. Other assumed costs give 1.13x to 1.27x. Limit 31 already gives 1.11x; beyond 63 nothing is added.
**What could go wrong:** the linear-attention layers keep two states, 16 tokens apart. Undoing 63 tokens needs the state before the pass plus the updates of all its groups (each full extra copy is 63MB). `n <= 16` also selects the paths in `moe()`, `foresee()` and the n-gram reads. More reads at 5GB. Every batch size must stay bit-identical.
**Smallest experiment (no code):** warm cache, `eval --ids p2k.txt --batch 16|32|64 --gen 0`, alternating, three times. If 64 is not at least 25% cheaper per token than 16, drop it.

## 2. A drafter that learns while writing, for models without a look-ahead block
**Source:** [Just-in-Time Speculative Decoding](https://arxiv.org/abs/2612.35758), [code](https://github.com/ayoubhammal/jit-speculation).
**Mechanism:** kernel ridge regression from the main model's last hidden states to the next ones, updated after every pass, rejected guesses included. No training beforehand. This is not the rejected correction of the look-ahead block; it is the whole drafter.
**Gain:** none for models that have a look-ahead block. For Llama, Mistral, Qwen3 and the like, which have only copy guesses here, the paper reports 2.0-2.7x against 1.2-1.5x for copying, but with *trees*, which are rejected here. For a chain I calculate **1.2-1.7x**: hit rate 0.5-0.6 [A], further token 10-25% of a pass [A], best of 1-3 guesses. We have no measurement for either input.
**What could go wrong:** the chain may hit less often. Each guess needs the output head (h = 4096, 128k words, 4 bits: about 300MB read, some 6 ms). The paper's memory (8192 pairs at h = 4096) is about 800MB; 1024 pairs are about 60MB, with unknown quality. It starts weak (3.4 tokens per pass in the first 256 tokens, 5.0 after 8192), and a frozen regressor is nearly useless (1.10x).
**Smallest experiment:** dump the last hidden states of Qwen3-0.6B (`small/`) over two 2000-token answers and fit in numpy. Chain hit rate at 256/1024/4096 pairs against copying alone; below 0.45 at 1024 pairs, drop it.

## 3. Give up lost guesses in the middle of a pass
**Source:** [FASER](https://arxiv.org/abs/2604.20503) (guess outside the best K of the intermediate logits: up to 95% accurate, but only about 9% of guesses dropped on average), [HiSpec](https://arxiv.org/abs/2510.01336) (needs trained exits).
**Mechanism:** after layer 20 or so, score the guess against its rivals; if it looks lost, drop it and everything behind it. Earlier rows do not depend on later ones, so the output stays the same; a false alarm costs only time.
**Gain:** **about 2%, at most 4%.** 0.57 lost x 11 ms x 70% detected [A] x half the layers = 2.2 ms of a 102 ms step; 3.9% if a further token costs 20 ms. At 5GB about 2-3%, as saved reads replace saved computing.
**What could go wrong:** this model has no trained exits, so the middle layers may not tell. The reads of later layers may already be under way.
**Smallest experiment:** record the hidden state after layers 10, 20 and 30 for guessed tokens, and score only the look-ahead block's 20 best words with the final norm and head. Needed: 50% of lost guesses found at 3% false alarms by layer 20.

## 4. A measured cost curve instead of one slope
**Source:** [HybridSpec](https://arxiv.org/abs/2611.04055) (Qwen3.5/3.6-35B-A3B, the nearest relatives), [EVICT](https://arxiv.org/abs/2605.00342), [TableTune](https://arxiv.org/abs/2610.38968).
**Mechanism:** the engine assumes every further token costs the same. In fact the first adds 188 distinct experts, the seventh 80 [M: `t_code.bin`]. Keep a running cost per pass length and choose the best length, instead of stopping at the first guess that does not pay.
**Gain:** **0.7-1.7%** [S: chains drawn from the recorded confidences, cost shaped like the expert counts]. HybridSpec's 1.19x is against a fixed length, which we do not use.
**What could go wrong:** the gain is below the machine's noise, and rarely used lengths have stale costs.
**Smallest experiment:** offline, on the 8-guess recordings the "guesses" helper is preparing. Under 2% there: leave it.

## Checked and not worth building
| Idea | Why not |
|---|---|
| Cost forecast per guess ([SpecFit](https://arxiv.org/abs/2610.15417)); deciding after the first router (HybridSpec) | Reads per guess vary (46 +- 21 at 5GB), but knowing them *perfectly* is worth 0.03-1.3 ms per guess [S]; the first layer's reads correlate only 0.26 with the rest |
| Better coupling above temperature 0 | Matches 0.431 / 0.776 (Japanese / code); the limit for any lossless one-token method is 0.446 / 0.781 [M]. [Block verification](https://arxiv.org/abs/2403.10444) would make the text depend on the guesses |
| Reusing guesses behind a wrong one | 16 of 67 such tokens would fit [M], and the look-ahead block drafts them again anyway |
| Guesses from the previous position's runners-up ([LogitSpec](https://arxiv.org/abs/2507.01449)) | 0 to +2 points, within noise [M] |
| Drafting further to steer the cache ([H-OPT](https://arxiv.org/abs/2612.35846)) | A *perfect* forecast raises their hit rate from 0.783 to 0.808; each extra guess costs 4.3 ms here; close to rejected ideas |
| Drafting with resident experts ([CCAMoE](https://arxiv.org/abs/2611.28550), [RIVET](https://arxiv.org/abs/2612.01990)) | A 40-layer draft pass against 4.3 ms per look-ahead guess |

## Ranking
1. **Longer copy passes:** the only gain for the main model above noise, and only when files are rewritten. Test first; it takes minutes.
2. **Learning drafter:** the largest possible gain, but only for models without a look-ahead block, and the least certain.
3. **Dropping lost guesses:** about 2%; only if the recording shows that the middle layers can tell.
4. **Cost curve:** about 1%; decide offline.

For Qwen4 on ordinary text I found nothing that promises more than a few percent. The work belongs in the fixed 75 ms per pass and, at 5GB, in the reads.
