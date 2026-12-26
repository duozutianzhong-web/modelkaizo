# A weight format of our own, nearer to the original and smaller: the plan

26 December 2026. [C] calculated, [M] measured, [P] published by others, [A] assumed. PC of the figures: DDR5-5600, 8 cores, SSD of 7 GB/s, 5 GB of RAM for the engine; -30 / +15%.
**Rule:** a format goes into the product only if it is at or under today's distance from the ORIGINAL model in EVERY kind of text that is measured. The words of an answer change; its quality must not fall.

**Stages (built at the same time, each usable by itself)**
1. **Only the fixed weights change, kinds the engine already reads.** 2,080 -> about 1,400 MB per pass, experts as they are: 36 / 39 -> 44 / 48 tok/s with the planned engine pieces [C]. No new kernels: tensors of other public files of the same model, or made from the original.
2. **The trellis format below, for fixed weights and experts, made from the original:** 49-60 / 56-68 with the planned pieces [C].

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

Not compared side by side with today's kernels; by the numbers in RESEARCH.md it is not slower.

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
| AVX-VNNI | 84 / 182 / 387 (22) | 84 / 192 / 391 (32) | 76 / 189 / 390 (39) | 59 / 159 / 449 (23) | 86 / 261 / 425 (60) | 80 / 241 / 373 (65) |
| AVX2 | 75 / 157 / 270 (19) | 77 / 169 / 273 (30) | 69 / 155 / 271 (35) | 53 / 142 / 322 (20) | 86 / 233 / 319 (60) | 79 / 201 / 286 (65) |

With 256 bits the unpacking is the limit here, not the memory: a CPU with less memory per core gains more from the smaller weights than this one.

**Candidates** [C, `cand.py`, `ssd.py`]. Own format with feedback .62, bits split for the fewest RAM bytes at EQUAL predicted distance:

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
- AVX2 within 1 tok/s of these (planned AVX2 kernels assumed). 16 cores, DDR5-8000, SSD 14: 74-87 / 92-102 [A: 16 cores 5/3 as fast as 8].
- **The SSD stops being the limit for text; the RAM stays it.** Freed RAM holds 2,550-2,800 experts instead of 1,800. The replay gives 44 MB per word for today's text where the engine measured 62, so read the column as ratios.
- Not in it: bits by router weight (4-10% fewer expert bytes), lossless coding on top (3-4% at best on today's experts, less on a trellis).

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
- First programs, tried on slices only and not part of the engine: `own-format/kern.cpp` (unpacking and products on AVX-512 and AVX2, checked against plain code), `trellis.py` (search for the best path), `real.py`, `dense.py` (error on real weights), `fetch.py` (reads slices of the original), `cand.py` (split of the bits).
