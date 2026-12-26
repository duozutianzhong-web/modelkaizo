# A weight format of our own, nearer to the original and smaller: the plan

26 December 2026. [C] calculated, [M] measured, [P] published by others, [A] assumed. PC of the figures: DDR5-5600, 8 cores, SSD of 7 GB/s, 5 GB of RAM for the engine; -30 / +15%.
**Rule:** a format goes into the product only if it is at or under today's distance from the ORIGINAL model in EVERY kind of text that is measured. The words of an answer change; its quality must not fall.

**Stages (built at the same time, each usable by itself)**
1. **Only the fixed weights change, kinds the engine already reads.** 2,080 -> about 1,400 MB per pass, experts as they are: 36 / 39 -> 44 / 48 tok/s with the planned engine pieces [C, RAM only]; without them, PC a with AVX2: 29 / 35 -> 36 / 42 [C, by tensor]. No new kernels: tensors of other public files of the same model, or made from the original.
2. **The trellis format below, for fixed weights and experts, made from the original:** 49-60 / 56-68 with the planned pieces [C, RAM only]; without them 37-39 / 43-46 with AVX2 and 43-48 / 52-57 with AVX-512 [C, by tensor]. The fixed weights are better off in N4, see "Speed by tensor".

## The format of stage 2
**Bit-shift trellis with a window of 6 bits.** Each weight is an entry of a table of 64, chosen by its own 3 bits and the 3 before them (2-bit variant: own 2 and 4 before). A scale for each 64 weights. Found with Viterbi against the original, errors passed on to the columns that follow.

| Gaussian numbers [C] | bits | squared error | worth |
|---|---|---|---|
| IQ3_XXS (our gate / up) | 3.06 | .0312 | 2.50 bits |
| IQ3_S (our down) | 3.44 | .0166 | 2.96 |
| trellis, 3 bits, 8 states | 3.0 | .0234 | 2.71 |
| trellis, 2 bits, 16 / 32 states | 2.0 | .0828 / .0798 | 1.80 / 1.82 |
| QTIP, 65,536 states [P, [2406.11235](https://arxiv.org/abs/2406.11235)] | 2.0 | .069 | 1.93 |

**Real weights** [M, `real.py`]: four experts of layers 5 and 37, public original against the public stock file with our formats, weighted with the importance matrix. Ours without error feedback, first 64 rows of each matrix:

| | today's file | trellis 3 bits | trellis 2 bits |
|---|---|---|---|
| gate | .0293 (3.06 b) | .0216 | .072 |
| up | .0316 (3.06 b) | .0235 | .076 |
| down | .0116 (3.44-4.31 b) | .0208 | .071 |

At equal error that is worth about .2 bit in gate and up; the rest must come from error feedback.
**Fixed weights are harder** [M, one slice each, `dense.py`]: 3 bits give .034 (qkv_gate), .026 (ssm_out), .025 (head), .030 (hc_up), **.055 (router: leave it alone)**. Heavy tails (kurtosis 7.5-14.5 against 3.3-3.9 in the experts). Today they have .0017 to .00004.

**Speed of unpacking** [M, `kern.cpp`, one thread of the cloud processor beside other work, equal to plain code in the check]:

| G products/s, 1 / 4 inputs | from cache | from RAM |
|---|---|---|
| AVX-512, 2 bits | 57 / 140 | 23 / 49 |
| AVX-512, 3 bits | 47 / 101 | 22 / 76 |
| AVX2, 3 bits, 32 entries | 24 / 48 | 14 / 33 |
| AVX2, 3 bits, 64 entries | 18 / 35 | 11 / 21 |
| big trellis on Zen 3 [P, [basalt](https://github.com/jesdga95/basalt/pull/3460)] | 9.5 / 34 (8 inputs) | |

Side by side with today's kernels (further down) R3 and R4 are faster than today's expert kinds, but with 256 bits only half as fast as N4 and K5 at one input [M].

**The layout** is written down in `engine/src/qmat.h` (R2, R3, R4) with the plain code that reads it in `qmat.cpp`; `put_ring()` writes it. Differences from the figures above, squared error [C, `ring.cpp`, trained tables, not yet rounded to 7 bits, exact scales; "tails": a mixture with kurtosis of about 4.8]:

| | Gaussian, 2 / 3 / 4 bits | tails, 2 / 3 / 4 bits |
|---|---|---|
| 3 new bits + the 3 before, no ring (the plan) | - / .0233 / - | |
| 2 bits from a word that is read on, the rest from planes, no ring | .0806 / .0229 / .0067 | .0852 / .0249 / .0082 |
| the same in rings of 32 weights | .0821 / .0231 / .0068 | .0866 / .0251 / .0082 |
| and window 63 - w = the opposite of window w (**taken**) | .0814 / .0225 / .0071 | .0857 / .0245 / .0086 |

- A ring stands for itself: no state to carry, any block can be read or fed back alone. The mirrored table halves the lookups of AVX2.
- Values are odd numbers from -127 to 127 (7 bits, so that AVX2 can add two products in 16 bits). Rounding a value by d adds about d^2 to the error.
- Scales: 4 bits per 64 weights into 16 free sizes (a quarter octave apart reaches 13.5-fold), and a bfloat16 per row. With 2,048 inputs 2.08 / 3.08 / 4.08 bits per weight in all, with 512 inputs 2.13 / 3.13 / 4.13.
- In a model file: vector `ring.tables` with 48 numbers per table (32 values, then 16 steps); `lut` of a matrix is the number of its table. Inputs are padded to 256 and rows to 16 as in the other kinds; padding has no weight in the search, padded rows have size 0.
- The plane bits of the four inputs j share a byte. In a first version each j had bytes of its own: prototypes at 1 / 4 inputs, 2,048 wide, 4 threads, from L2, G products/s first -> now [M]: R3 AVX-512 211 -> 278 / 448 -> 470, AVX2 77 -> 90 / 158 -> 173; R4 177 -> 259 / 377 -> 458, 59 -> 90 / 135 -> 170. R2 has no planes: 319 / 525, 81 / 167.
- The engine's kernels, 2,048 inputs wide, 4 threads of the cloud processor, out of RAM, G products/s at 1 / 4 / 60 inputs (GB/s of weights at 1) [M]:

| | R2 | R3 | R4 | IQ3_XXS | Q4_K | Q6_K |
|---|---|---|---|---|---|---|
| AVX-512 | 242 / 515 / 704 (63) | 125 / 383 / 698 (48) | 105 / 330 / 700 (54) | 127 / 348 / 664 (49) | 103 / 324 / 666 (73) | 102 / 298 / 533 (84) |
| AVX-VNNI | 94 / 224 / 503 (24) | 95 / 230 / 531 (36) | 82 / 215 / 499 (42) | 59 / 159 / 449 (23) | 86 / 261 / 425 (60) | 80 / 241 / 373 (65) |
| AVX2 | 81 / 173 / 316 (21) | 82 / 183 / 322 (32) | 73 / 180 / 320 (37) | 53 / 142 / 322 (20) | 86 / 233 / 319 (60) | 79 / 201 / 286 (65) |

With 256 bits the unpacking is the limit here, not the memory: a CPU with less memory per core gains more from the smaller weights than this one. For 32 weights of R3 it takes about 10 operations (rotation and planes 1.5, lookup 8), against 5-6 in Q4_K; then AVX2 needs 3 per input for the products, Q4_K 2.3, since only one pair of 7-bit values fits into 16 bits. Another place of the bits saves at most 1.5 [C].

**Candidates** [C, `cand.py`, `ssd.py`]. Own format with feedback .62, bits split for the fewest RAM bytes at EQUAL predicted distance. **The two columns of tok/s count the RAM only and are too high.** By tensor, without planned pieces, AVX2 | AVX-512: today 29 / 35 | 31 / 38 instead of 35 / 39; own, r = 1 (as fixed R3 and experts R3) 39 / 46 | 48 / 57 instead of 53 / 58. The other rows were not calculated anew:

| | fixed / expert bits | fixed MB per pass | RAM MB per word | SSD MB per word | tok/s now | all pieces |
|---|---|---|---|---|---|---|
| today | 7.2 / 3.30 | 2,092 | 1,563 / 1,133 | 44 / 73 | 35 / 39 | 38 / 42 |
| public trained file | 6.6 / 2.9 | 1,912 | 1,408 / 1,008 | 29 / 54 | 40 / 46 | 43 / 50 |
| own, r = 1 | 3.4 / 3.1 | 973 | 987 / 770 | 18 / 40 | 53 / 58 | **57 / 63** |
| own, r = 2 | 3.8 / 3.1 | 1,112 | 1,054 / 812 | 19 / 42 | 50 / 55 | **54 / 61** |
| own, r = 8 | 4.8 / 3.0 | 1,379 | 1,175 / 878 | 22 / 45 | 46 / 52 | **50 / 57** |
| own, r = 32 | 5.5 / 2.8 | 1,593 | 1,236 / 899 | 20 / 42 | 45 / 52 | **49 / 58** |

- Without any gain from error feedback the own format gives 44-51 / 49-55 with all pieces.
- Half the error by training on GPUs (we have none): 58-64 / 70-75.
- **Wrong before: "AVX2 within 1 tok/s".** With the measured kernels AVX2 is 9-11 tok/s behind AVX-512 for fixed R3 (own, r = 1) and 6-9 for fixed R4 on PC a [C, by tensor]. 16 cores, DDR5-8000, SSD 14: 74-87 / 92-102 [A: 16 cores 5/3 as fast as 8].
- **The SSD stops being the limit for text; the RAM stays it.** Freed RAM holds 2,550-2,800 experts instead of 1,800. The replay gives 44 MB per word for today's text where the engine measured 62, so read the column as ratios.
- Not in it: bits by router weight (4-10% fewer expert bytes), lossless coding on top (3-4% at best on today's experts, less on a trellis).

## Speed by tensor [C, `own-format/tensors.py`]
Every matrix is limited by its kernel AND by the RAM; the figures further up took the RAM only. **No pieces that are only planned are in here.** --ram 5, tok/s text / code, in brackets a slow and a fast case.
PC a: 8 cores, DDR5-5600, SSD 7 GB/s. PC b: 6 cores, DDR4-3200, SSD 3.5 GB/s. Kernel speeds [M] with 1 to 6 inputs. AVX-512 on the PCs in the middle case at .75 / .6 of the units of the cloud processor [A].

| PC a | AVX2 | AVX-VNNI | AVX-512 |
|---|---|---|---|
| today | 29 / 35 (22-34 / 25-43) | 30 / 36 (23-35 / 26-44) | 31 / 38 (23-37 / 26-48) |
| stage 1: fixed 1,390 MB (N4, some K5) | 36 / 42 (28-42 / 30-51) | 37 / 43 (28-43 / 31-53) | 39 / 46 (28-47 / 32-58) |
| all fixed in N4, 1,333 MB | 37 / 42 (28-43 / 31-52) | 38 / 44 (29-44 / 32-54) | 40 / 47 (29-48 / 32-59) |
| **the same, experts R3-R3-R3** | 39 / 46 (30-46 / 33-56) | 40 / 48 (31-47 / 35-58) | 42 / 51 (31-50 / 35-63) |
| experts R3-R3-R4, fixed 1,500 MB | 36 / 41 (27-42 / 30-51) | 37 / 43 (28-43 / 31-52) | 38 / 45 (28-45 / 31-56) |
| experts R3-R3-R4, fixed 1,300 MB | 37 / 42 (28-44 / 31-52) | 38 / 44 (29-45 / 32-54) | 40 / 47 (29-48 / 32-59) |
| experts R3-R3-R4, fixed 1,100 MB | 35 / 41 (27-42 / 30-51) | 37 / 43 (28-44 / 31-54) | 41 / 48 (29-51 / 32-62) |
| stage 2: fixed R4 (1,265 MB), experts R3-R3-R3 | 37 / 43 (28-43 / 32-53) | 39 / 46 (30-46 / 34-56) | 43 / 52 (31-51 / 36-65) |
| stage 2: fixed R3 (981 MB, error too high for some), experts R3-R3-R3 | 39 / 46 (30-47 / 34-57) | 42 / 50 (33-50 / 37-61) | 48 / 57 (35-57 / 39-72) |

| PC b | AVX2 | AVX-VNNI | AVX-512 |
|---|---|---|---|
| today | 17 / 20 (13-20 / 15-24) | 18 / 21 (14-20 / 15-25) | 18 / 21 (14-21 / 15-27) |
| stage 1: fixed 1,390 MB (N4, some K5) | 21 / 24 (17-25 / 18-30) | 22 / 25 (17-25 / 18-31) | 22 / 26 (17-27 / 18-33) |
| all fixed in N4, 1,333 MB | 22 / 25 (17-25 / 18-30) | 22 / 26 (18-26 / 19-31) | 23 / 26 (17-28 / 18-34) |
| **the same, experts R3-R3-R3** | 23 / 27 (19-27 / 20-32) | 24 / 28 (19-28 / 21-34) | 24 / 28 (19-29 / 20-36) |
| experts R3-R3-R4, fixed 1,500 MB | 21 / 24 (17-24 / 17-29) | 22 / 25 (17-25 / 18-30) | 22 / 25 (17-26 / 18-32) |
| experts R3-R3-R4, fixed 1,300 MB | 22 / 25 (17-25 / 18-30) | 23 / 26 (18-26 / 18-31) | 23 / 26 (18-28 / 18-34) |
| experts R3-R3-R4, fixed 1,100 MB | 21 / 24 (17-25 / 18-30) | 22 / 25 (17-26 / 18-31) | 23 / 26 (18-30 / 18-35) |
| stage 2: fixed R4 (1,265 MB), experts R3-R3-R3 | 22 / 26 (17-26 / 19-31) | 23 / 27 (18-27 / 20-33) | 25 / 29 (19-30 / 21-37) |
| stage 2: fixed R3 (981 MB, error too high for some), experts R3-R3-R3 | 24 / 27 (19-28 / 21-33) | 26 / 29 (20-30 / 22-36) | 28 / 32 (21-34 / 23-41) |

| cloud, 4 vCPU | AVX2 | AVX-VNNI | AVX-512 |
|---|---|---|---|
| today | 15 / 17 (13-16 / 15-19) | 16 / 18 (13-17 / 15-20) | 18 / 21 (15-20 / 18-24) |
| stage 1: fixed 1,390 MB (N4, some K5) | 18 / 20 (15-19 / 17-22) | 19 / 21 (16-20 / 18-23) | 22 / 25 (19-24 / 21-28) |
| all fixed in N4, 1,333 MB | 18 / 20 (16-19 / 17-22) | 19 / 21 (16-20 / 18-23) | 22 / 26 (19-25 / 21-28) |
| **the same, experts R3-R3-R3** | 19 / 22 (17-21 / 19-23) | 21 / 23 (18-22 / 20-25) | 24 / 28 (20-26 / 23-31) |
| experts R3-R3-R4, fixed 1,500 MB | 18 / 20 (16-19 / 17-22) | 19 / 21 (16-21 / 18-23) | 22 / 25 (18-24 / 20-28) |
| experts R3-R3-R4, fixed 1,300 MB | 18 / 20 (16-19 / 17-22) | 19 / 22 (17-21 / 18-24) | 23 / 26 (19-25 / 21-29) |
| experts R3-R3-R4, fixed 1,100 MB | 16 / 18 (14-16 / 16-19) | 17 / 20 (15-17 / 17-21) | 22 / 26 (19-24 / 21-28) |
| stage 2: fixed R4 (1,265 MB), experts R3-R3-R3 | 17 / 20 (15-17 / 17-21) | 18 / 22 (16-19 / 18-23) | 24 / 28 (21-26 / 24-31) |
| stage 2: fixed R3 (981 MB, error too high for some), experts R3-R3-R3 | 17 / 20 (15-18 / 18-21) | 19 / 23 (17-20 / 20-24) | 26 / 31 (23-28 / 26-34) |

- **How far to trust it.** Passes without the SSD come out within 13% of the engine's own split [M], but the RAM (50 GB/s) and what is no matrix were taken from that split. With the tokens per pass that six replies really kept: 12.6-18.4 tok/s against 13.6-17.9 measured, -9 to +4%. With the recorded guesses, as in the tables: AVX-512 18 / 21 against 13-15 / 18-21, AVX2 15 / 17 against 10.2-13.4 / 10.8-15.9, so up to 1.6 times the older and 1.1 times the newer measurement. Read the PC figures as ratios.
- What the assumptions do, PC a, AVX2, code, today -> all fixed in N4 (35 -> 42): the larger of the two times instead of a smooth join of them 38 -> 47; compute -20% 33 -> 40; RAM -15% 33 -> 40; half of the reading time waited instead of .32 31 -> 38; everything that is no matrix as slow as on the cloud machine 30 -> 35.
- **A thread of the cloud machine was a whole core, not half of one** [M]: 3.6 GHz, 2.0 products of 256 bits and 1.97 of 512 bits per clock on all four threads at once. So the PCs get cores x clock only: PC a 2.8 times the four threads (2.25-3.5), PC b 1.75 times (1.4-2.1) [A].

ms of a pass of 3 tokens on PC a, AVX2 / AVX-512. PC b takes about 1.7 times as long:

| tensors | now, MB | now | K5 | N4 | Y3 | R4 | R3 | error x 1,000 [M]: N4 / Y3 / R4 / R3 |
|---|---|---|---|---|---|---|---|---|
| linear qkv_gate | K5, 531 | 7.8 / 7.7 | now | **6.1 / 5.9** | 8.0 / 5.9 | 7.8 / 5.7 | 7.0 / 4.6 | 7 / 20 / 14 / 32 |
| linear ssm_out | B8, 267 | 3.8 / 3.6 | 2.6 / 2.6 | **2.0 / 2.0** | 2.7 / 2.0 | 2.6 / 1.9 | 2.3 / 1.5 | 6 / 18 / 9 / 26 |
| attention q | B8, 178 | 2.5 / 2.4 | 1.7 / 1.7 | **1.4 / 1.3** | 1.8 / 1.3 | 1.7 / 1.3 | 1.5 / 1.0 | 8 / 23 / 28 / 51 |
| attention output | B8, 89 | 1.3 / 1.2 | 0.9 / 0.9 | **0.7 / 0.7** | 0.9 / 0.7 | 0.9 / 0.6 | 0.8 / 0.5 | 6 / 18 / 10 / 27 |
| attention k, v; beta_alpha | B8, 26 | 0.4 / 0.4 | 0.3 / 0.3 | **0.2 / 0.2** | 0.3 / 0.2 | 0.3 / 0.2 | 0.2 / 0.2 | 9 / 24 / 34 / 59 |
| mixing down | B8, 192 | 2.7 / 2.6 | 1.9 / 1.8 | **1.5 / 1.4** | 1.9 / 1.4 | 1.9 / 1.4 | 1.7 / 1.1 | 6 / 18 / 8 / 25 |
| mixing up | B8, 180 | 2.6 / 2.4 | 1.8 / 1.7 | **1.4 / 1.3** | 1.8 / 1.3 | 1.8 / 1.4 | 1.6 / 1.1 | 8 / 22 / 24 / 46 |
| shared gate, up | K5, 59 | 0.9 / 0.9 | now | **0.7 / 0.7** | 0.9 / 0.7 | 0.9 / 0.6 | 0.8 / 0.5 | 7 / 20 / 14 / 33 |
| shared down | K5, 29 | 0.4 / 0.4 | now | **0.3 / 0.3** | 0.4 / 0.3 | 0.4 / 0.3 | 0.4 / 0.3 | 6 / 19 / 8 / 26 |
| head | K6, 417 | 6.2 / 6.1 | 5.2 / 5.2 | **4.1 / 4.0** | 5.4 / 4.0 | 5.2 / 3.9 | 4.7 / 3.1 | 6 / 17 / 6 / 22 |

- **N4 is the best kind for every fixed tensor over both instruction sets and both PCs, unless R3 is near enough:** mean time against N4 with 1 / 3 inputs: K5 1.30 / 1.29, Y3 1.08 / 1.16, R4 1.03 / 1.12, R3 .84 / .96. On AVX2 it is unpacked 2.4 times as fast as R3 and R4 [M, one input], on AVX-512 it loses 3-5% to R4. It is also nearer to the matrix than R4 on each tensor tried: heavy tails suit its uneven steps and its size for each 32 weights. The kernels exist.
- The errors are of 1 to 5 slices of 32-64 rows, today's file written anew, without error feedback and with trellis tables for Gaussian numbers; tables made for heavy tails would bring R4 nearer. R2 (.08-.13) is left out everywhere; R3 is too far for attention q, k, v and mixing up (.046-.059). **For the others nobody knows yet which error is allowed**, N4 included (.006-.009 against .00004-.002 today): this needs the distance per kind of text.
- Fastest kinds at a given size (within 1% the most exact), routers, indexer and n-gram as they are: 1,500 MB = K5 for qkv_gate, attention q and shared down, the rest N4; 1,300 = N4, but R4 for ssm_out and mixing down, Y3 for attention k, v and shared down; 1,100 = Y3, but N4 for attention k, v and shared gate, up, R4 for mixing down. Mean error .0043 / .0074 / .0178; everything in N4 has .0066 at 1,333 MB.
- Fixed weights of 1,100 MB are slower on AVX2 than 1,300 MB: they need Y3, which is unpacked slowest of all.
- Experts, ms of a pass of 3 tokens, today / R3-R3-R3 / R3-R3-R4 / R2-R2-R3: PC a AVX2 18.6 / 16.0 / 16.8 / 15.1, AVX-512 13.9 / 12.0 / 13.0 / 9.5; PC b AVX2 30.9 / 26.7 / 28.2 / 24.9, AVX-512 25.5 / 21.5 / 23.3 / 17.2. R3-R3-R4 is 3.2% larger than today's experts (3.41 against 3.30 bits), which costs most of what the faster arithmetic gains: +0-2% tok/s with 256 bits on the PCs. It buys accuracy, not speed. R3-R3-R3 brings +6-9%, but its down matrix has an error of .0208 against .0116 today.

**How much faster must R3 and R4 become with 256 bits?**
- As the kind of the fixed weights: 1.5 times to draw level with N4 on both PCs (1.75 on the cloud machine), 3 times to be 5-7% ahead; with unpacking for nothing the most is +6-10%. **Not worth it**, unless R4 proves nearer to the original at the same size.
- As the kind of the experts: R3-R3-R3 pays today (+6-9%); 1.5 times as fast +11-13%. R3-R3-R4 needs 1.5 times for +3-6%.

## Making it on the six machines [C]
Download 70 GB in pieces (30 min at 40 MB/s, a sixth each: minutes, if the hub does not slow us down). Calibration: 512,000 words layer by layer, about 1 h on six. Search with 8-16 states and error feedback: well under 1 h. Disk: a layer (1.8 GB) at a time plus 9-12 GB of result. Together **an estimated 3-6 h of machine time**, after the encoder, two kernels per instruction set and the pack kind are written. Training or distillation on top: not without GPU.


## Made from the original: first results
`engine/make/run.sh FIRST LAST` makes all experts of these layers, gate and up in R3, down in R4. Output of whole experts against the original's, squared and relative, on 36,900 words of other documents than the 200,000 that the search has seen [M]:

| layer | today | ours | mean / median of the ratios | experts farther than today's | MB of the layer, today / ours |
|---|---|---|---|---|---|
| 5 (first settings of the feedback) | .0423 | .0199 | .47 / .45 | 4 of 256 | 321 / 345 |
| 20 | .0447 | .0280 | .63 / .63 | none | 350 / 345 |
| 20, R3 in all parts | .0447 | .0422 | .95 / .96 | 65 of 256 | 350 / 312 |

- So this mixture is nearer to the original, not smaller. R3 in all parts (3.1 bits, `KINDS=333`) is smaller and as near as today's on average, a quarter of the experts farther (worst 1.39). After 50,000 words 24 experts of layers 5, 20 and 37 had .91 of today's error with it, layer 20 alone 1.08.
- Feedback must not trust the words seen too much: with a light hand on 14,000 words it made new text worse than no feedback. How much is now chosen for each expert on words held back.
- Fixed matrices, R3 with feedback against without: .15 to .75, mostly about .5; all of them still far from today's 5.6 to 8.5 bits.

## Sources
- Original: Qwen/Qwen4-35B-A3B on Hugging Face, 113.65 GB bf16, 41 GB of it the n-gram table; readable in ranges, about 40 MB/s, few connections.
- Our model = original + the public rank-2 LoRA (69 MB) in SC117/Qwen4-35B-A3B-abliterated-UD-GGUF; other tiers of the same repository hold the same tensors in other kinds.
- Leave alone: routers, block indexer, n-gram projections (bf16, 110 MB).
- First programs, tried on slices only and not part of the engine: `own-format/kern.cpp` (unpacking and products on AVX-512 and AVX2, checked against plain code), `trellis.py` (search for the best path), `real.py`, `dense.py` (error on real weights), `fetch.py` (reads slices of the original), `cand.py` (split of the bits), `tensors.py` (speed by tensor, with the kernel speeds in it).
