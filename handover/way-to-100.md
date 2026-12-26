# The way to 100 tokens/s for Qwen4-35B-A3B with unchanged output (2026-12-26)

**[M]** measured here or by other helpers, **[C]** calculated with my cost model, **[A]** assumed, **[L]** from a paper. No PC has been measured: all PC figures are [C] on assumed bandwidth and computing power. "Text" is Japanese.

**Result.** With all weights in RAM (32 GB) and four levers together, code reaches about 100-115 tok/s from about 105-110 GB/s of real read bandwidth (DDR5-8000 on Intel, the fastest laptops just miss it). DDR5-5600 ends near 85. Copying passes 100 from DDR5 on, and on DDR4 if nearly all copied tokens are right. Japanese text at temperature 1 reaches 100 only with four memory channels. **With 8 GB of RAM I found no way to 100 for text or code.**

## 1. The law behind it
Speed = bandwidth x tokens kept per pass / bytes per pass.
- Every pass reads 2,092 MB of fixed weights [M]: linear layers 860, output head 417, mixes 370, attention 315, routers and shared experts 130.
- Experts: 416 MB for the first token, then 244, 203, 149, 159, 123, 134, 104 MB per further token [M, one code trace].
- One guess of the look-ahead block: about 101 MB.

At 100 tok/s a printed token may cost 430 MB at 43 GB/s, 750 at 75 and 1,080 at 108.

| Check on this machine (37 GB/s) | model | measured |
|---|---|---|
| pass of one token / each further one / 40 tokens | 75 / +9 / 360 ms | 75 / +11 / 437-680 ms |
| 12 GB: text; code | 16-19; 27 tok/s | 16.4-17.8; about 25 |
| 5 GB (measured 13 ms waiting put in): text; code | 14-16; 20 | 12-15; 16 |

Fitted: 4.7 ms work per token, 2.6 ms per pass, 1.6 ms per guess. The model is 8-25% too fast for code and too fast for long passes; read everything below with that in mind.

## 2. PCs and levers: tok/s at temperature 1, all weights in RAM [C]
**P** proof for the output head; **D** cheap drafter in the processor's cache; **K** work per token -30%, coordination -40%; **T** look-ahead block trained further, 22% fewer misses.
Text: the easier of two recorded prompts (58% of guesses right); the harder one (43%) is 15-20% slower. Code: 78% right, one prompt. Copying: 98% right, passes of 15 / 63 guesses.

| PC (GB/s assumed) | text now | P | D | K | T | all | code now | P | D | K | T | all | copying |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| Cloud, 4 vCPU (37) | 19 | 20 | 21 | 21 | 21 | 25 | 27 | 27 | 31 | 29 | 29 | 39 | 70 / 69 |
| DDR4-3200 (43) | 24 | 24 | 26 | 25 | 27 | 32 | 33 | 35 | 37 | 35 | 36 | 45 | 91 / 95 |
| DDR5-5600 (75) | 42 | 43 | 46 | 43 | 47 | 55 | 59 | 61 | 67 | 62 | 65 | 82 | **166 / 180** |
| same, Ryzen with one CCD (62) | 37 | 37 | 39 | 37 | 40 | 48 | 50 | 51 | 57 | 53 | 56 | 68 | **144 / 161** |
| LPDDR5X-8533, 128 bit (105) | 52 | 55 | 57 | 56 | 56 | 71 | 72 | 74 | 80 | 77 | 77 | 99 | **182 / 174** |
| DDR5-8000, Intel (108) | 58 | 62 | 65 | 60 | 64 | 78 | 81 | 86 | 95 | 87 | 92 | **114** | **235 / 255** |
| 256-bit APU, CPU part (122) | 69 | 68 | 74 | 70 | 76 | 87 | 94 | 96 | **109** | 99 | **108** | **131** | **281 / 318** |
| 4 channels DDR5-6400 (170) | 88 | 93 | 94 | 92 | **100** | **117** | **119** | **131** | **144** | **135** | **135** | **167** | **365 / 407** |

Simulation noise +-3. If work per token is twice what I assume, code with all levers falls from 111 to 96 (DDR5-8000) and from 84 to 71 (DDR5-5600). Temperature 0: code 124 instead of 114 (DDR5-8000); hard text as slow as at temperature 1.

**RAM and SSD**, now / all levers [C, waiting fitted to two runs, +-20%]:

| | SSD 2 GB/s | 5 | 7 | 14 |
|---|---|---|---|---|
| DDR5-8000, 8 GB: text (75 MB per token) | 24/24 | 47/53 | 51/63 | 55/69 |
| DDR5-8000, 8 GB: code (115 MB) | 16/17 | 37/39 | 50/52 | 69/90 |
| DDR5-8000, 16 GB: text (9 MB) | 54/69 | 57/74 | 57/76 | 57/76 |
| DDR5-8000, 16 GB: code (31 MB) | 52/55 | 73/94 | 76/99 | 79/**105** |
| DDR5-5600, 8 GB: code | 16/16 | 36/37 | 47/50 | 51/67 |

## 3. The condition for 100: share of right guesses needed [C, all levers but T]
| DDR4-3200 | Ryzen, one CCD | DDR5-5600 | LPDDR5X | DDR5-8000 | 256 bit | 4 channels |
|---|---|---|---|---|---|---|
| 0.98 | 0.93 | 0.90 | 0.86 | 0.81 | 0.76 | 0.61 |

Today: text 0.43-0.58, code 0.78 [M]. This holds for guesses of 10 MB; at 100 MB each it takes 0.94 on DDR5-5600 and 0.85 on DDR5-8000. So the goal is a **better and almost free drafter**, not a bigger one. There is room: the likeliest next Japanese token has a mean share of 0.78 [M], yet the look-ahead block hits only 43%.

## 4. Ranked plan, each with its smallest deciding experiment
1. **Measure real PCs**: read bandwidth by thread count, time of passes of 1, 2, 4, 8, 16, 64 tokens. Everything here hangs on these two curves. Also tell users when their RAM runs below its rated speed: from DDR5-4800 to 6400 is a third more bandwidth, more than any single lever.
2. **D: approximate the drafter, not the model.** Guesses are checked anyway, so the look-ahead block may use fewer bits, fewer words and only cached experts: 10-30 MB that stay in the L3 cache [A]. Best lever that needs no training (+5 to 21%). *Experiment:* offline, share of right guesses with 3 bits and 16k words on the recorded prompts; stop if it loses more than 2 points.
3. **T: train the look-ahead block further**, main layers frozen, on the model's own answers (much Japanese), several steps deep, with a total-variation loss. [L]: Nemotron 3.5 at temperature 1 went from 3.79 to 4.61 tokens per pass; Qwen3.5-35B-A3B from 71 to 75% hits (code), 65 to 68% (chat). It needs a rented GPU, so **the user has to decide**. *Experiment:* a few million tokens, then hits on unseen Japanese and code; worth it from +4 points.
4. **K: work per token** (unsigned AVX2 weights, coarser regions). Small alone; counts once D and T lengthen the passes. *Experiment:* the overhead helper's profile.
5. **P: exact proof for the head.** Read the top bits of all rows and each row's error along 64 main directions, bound the rest by Cauchy-Schwarz, and read the remaining bits only of rows that could still be drawn. Tested on 20 recorded states, without margins for rounding; rows still open for five tokens together [M]: temperature 0 with 3 bits (219 MB) 9%; temperature 1 with 4 bits (282 MB) 7-13%. So 417 MB become about 235 or 300: 7% or 5% of a pass. Last because it needs a new file layout.
6. **Copy runs of 63 tokens**: +4 to 12% at 98% right (laptop -4%), +31 to 41% at 99.5%. *Experiment:* the one in research-decoding.md, on an 8-core PC.

## 5. Thought through and dropped
| Idea | Why |
|---|---|
| Coarse version of the model as drafter, fewer or only cached experts, skipped layers | Its own 2,092 MB must shrink too. DDR5-5600 text (direct: 46): 2 bits with 90 / 95% right 45 / 52; 3 bits with 95% 43. Only 1 bit with 90% gains (57), and I know of no evidence for that. Costs 0.6 GB of RAM |
| Skipping low bits or values that cannot change a rounded result | One of 6 bits less shifts the head's results by 3.5%, about one 8-bit step; the provable bound is 40 times larger, so nothing is provable |
| Rotated prefix for the head | Bound 12.7 against 15.9 at 3 bits; about 7 needed |
| Second candidate per guess (trees) | Right in 11% (text) and 5.5% (code) [M]: about +0.2 tokens for +7% time |
| Pinning weights in a 96 MB cache | At most 4% of a pass; D uses that space better |
| Two PCs per layer; SSD as memory channel | 160 exchanges a pass eat the 14 ms saved; SSD data goes through RAM first |
| Reuse between passes | Everything behind a wrong token depends on it |

Outside a single reply: eight replies at once give 119 tok/s in total on DDR5-5600 today [C], useful for judging search pages in parallel. Starting the answer while the user pauses before sending hides seconds but does not raise the speed.

## 6. Literature and rejected list
- **T**: [Breaking Entropy Bounds](https://arxiv.org/abs/2606.12370), [Nemotron 3.5](https://arxiv.org/abs/2610.38095). Near the rejected "learned correction of the look-ahead block", which was a small add-on after it (0.62 to 0.65 and 0.50 to 0.60 in `ad/`); this trains the block itself.
- **D**: nothing found for a CPU cache (one search); near: [SlimSpec](https://arxiv.org/abs/2605.10453), [VocabTrim](https://arxiv.org/abs/2506.22694). Not an external draft model.
- **P**: [CSV-Decode](https://arxiv.org/abs/2511.21702) proves the top k with clusters and keeps 18% of the rows. The rejected statistical screening had no proof.
- Coarse self-drafters ([SPEQ](https://arxiv.org/abs/2510.18525), [Elastic-SD](https://arxiv.org/abs/2604.14626), [DraftExpert](https://arxiv.org/abs/2607.24434)): the last two keep the draft in faster memory, which a CPU lacks.
- Bandwidth: a Ryzen CCD reads at most [64](https://old.chipsandcheese.com/?p=37385) to [70 GB/s](https://www.igorslab.de/von-jedec-bis-ddr5-9000-intel-arrow-lake-refresh-und-ryzen-9000-x3d-im-vergleich-der-ram-skalierung/5/); 122 for the 256-bit APU is one forum report; the others are 77-85% of the theoretical value.

## 7. Honest ceilings
- All guesses right, 16 a pass, all levers: 88 on this machine, 111 DDR4, 194 DDR5-5600, 268 DDR5-8000. **This cloud machine reaches 100 at most when copying almost without error** (104 calculated, and the model is too fast there).
- **Every model:** bytes per pass / tokens kept must stay below 430 MB (DDR4) to 1.1 GB (DDR5-8000). At 4 bits that allows 0.8 to 1.9 billion active weights without guesses. GLM-5.3-Flash reads 9.2 GB per token: with all 109 GB in RAM it needs at least 9 kept tokens per pass at 108 GB/s, so only copying.

Files: `model.py`, `table.py`; `alt.py` (closed formula as second check); `extra.py` (SSD, twice the work); `headbound*.py`; `second.py`.
