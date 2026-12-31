# The road to 100 tokens a second: what was tried, and what is left

State of 26 December 2026. The aim: at least 100 tokens a second (tok/s) with 5 GB of RAM on an ordinary PC without a GPU, with exactly the same output, for the main model Qwen4-35B-A3B.
This file keeps the numbers, so that nobody has to repeat the work.

**[M]** measured, **[R]** replayed or worked out from recordings or the weights of the real model, **[C]** calculated, **[P]** published by others, **[?]** the number was not found again when this file was written.
"Text" is Japanese and "code" is Python; every share comes from a few short recordings. "Cloud" is a rented machine: 4 virtual cores with AVX-512, about 37 GB/s from RAM as the kernels read it, an SSD of 2 to 3.4 GB/s.
"Fixed weights" are the 2.08 GB that every pass reads from RAM. Experts are read from the SSD through a cache. "Guesses" come from the model's look-ahead block and are checked by the whole model.

**In short:** with everything that is planned, new text or code does not reach 100 on any PC with two memory channels. The planned pieces bring roughly 17 to 29%. What is missing most is right guesses, then RAM speed (DDR4) and SSD speed (below 14 GB/s).

## 1. The road to 100

**No PC was measured. All PC figures are [C], with an uncertainty of about -30 / +15%.** The same model gives the cloud machine 16.7 tok/s for text (measured 13-14) and 18.4 for code (measured 21); with AVX2 13.7 / 15.5 (measured 10.2 / 10.8), so the table below, which is for AVX2, is probably too high.
Assumed: RAM reads 43 / 75 / 108 GB/s (DDR4-3200 / DDR5-5600 / DDR5-8000), 8 PC cores compute 3 times as fast as the 4 cloud cores, an SSD reaches 75% of its nominal speed, and the kernels read weights as fast as the RAM allows (on the cloud machine nearly true for one token, less so for four and with AVX2, section 2).

tok/s at 5 GB with AVX2 and 8 cores, text / code. The three columns on the right have all planned pieces and differ in the share of right guesses (today .58 / .78). "Expected" and "best case" are estimates:

| RAM, SSD in GB/s | today | all pieces, .61 / .81 | expected drafter, .67 / .84 | best case, .72 / .87 | share needed for 100 |
|---|---|---|---|---|---|
| DDR4-3200, 7 | 22 / 27 | 27 / 34 | 29 / 36 | 31 / 39 | not reached even at .97 / .99 |
| DDR5-5600, 7 | 32 / 36 | 39 / 45 | 41 / 46 | 44 / 49 | not reached even at .97 / .99 |
| DDR5-5600, 14 | 35 / 44 | 43 / 57 | 46 / 60 | 50 / 64 | .96 / .98 |
| DDR5-8000, 14 | 44 / 52 | 55 / 68 | 58 / 71 | 62 / 75 | .93 / .96 |

What each piece brings if it reaches its aim (text / code): a further token as cheap on AVX2 as on AVX-512 +6-12 / +6-11%; a guess in 2 instead of 4.5 ms +5 / +5-7%; guesses 3 points better +2 / +3-4%; 10% fewer reads by lending unused RAM to the experts +1-2 / +2-4%; simple packing +1-2 / +1-2%; together +19-25 / +24-30%.
Since this was calculated, simple packing has been closed (section 3), so the three columns with all pieces are 1-2% too high. Lending the memory of the attention index to the experts is built in since; what it brings on a PC was not measured.

The walls behind that:
- **DDR4: the speed of the RAM.** The fixed weights alone take 21.5 (text) and 12.2 ms (code) of every token kept; 100 tok/s allow 10 ms for everything.
- **DDR5: tokens kept per pass.** On DDR5-8000 text needs 7.3 instead of 2.1, code 11 instead of 3.5, even with all pieces.
- **A 7 GB/s SSD alone allows about 80 tok/s for code and 95 for text**, whatever the processor.
- Never waiting for the SSD would bring +2-13% for text and +11-40% for code.
- The only pair that comes close is DDR5-8000 with all pieces, no waiting and half of the wrong guesses gone: 98 for code, 76 for text.
- Copying from the conversation has long passes of its own and is not in the table. An older calculation gives it 131 (DDR5-5600) and 157 (DDR5-8000) at 14 GB/s.

**How good can guesses get?** The limit is not chance but how much a small drafter knows:

| | places | right at temperature 1 | right at temperature 0 | limit of any rule at temperature 1 |
|---|---|---|---|---|
| text, two recordings [R] | 390 / 424 | .434 / .559 | .441 / .583 | .446 / .566 |
| code [R] | 356 | .777 | .798 | .781 |

- In 33-49% of the misses the main model gives its best word at least 90%. About a sixth (text) and a quarter (code) of the misses would stay even with a very good drafter (KL 0.05).
- Share of right guesses by the drafter's distance from the model (KL in nats per word) [C from 582 recorded states]:

| KL | .01 | .03 | .05 | .1 | .2 | .35 | .7 | 1.1-1.7 |
|---|---|---|---|---|---|---|---|---|
| text | .96 | .93 | .91 | .87 | .82 | .78 | .69 | .53 |
| code | .975 | .96 | .945 | .93 | .90 | .87 | - | .73 |

- The look-ahead block has a KL of at least 2.1-2.6 (text) and 1.0 (code). Half of that would be +11 / +5 points: the best case above, an estimate nobody has shown from a start like this one.
- [P] A 0.6B drafter for an 8B model keeps about .87 per word at a KL of about .46 ([2612.04869](https://arxiv.org/abs/2612.04869)); the curve gives .85. Training there brought about 3 points. Ten times the data gives +0.08 tokens per pass, ten times the size +0.74 ([2505.07858](https://arxiv.org/abs/2505.07858)).

## 2. Where the time of a pass goes

Cloud machine, 5 GB, 26 December 2026. Text 13-14 tok/s, code 21; with AVX2 10.2 and 10.8 [M]. About 2.1 (text) and 3.4 (code) tokens are kept per pass.

| tokens in the pass | 1 | 2 | 3 | 4 | 6 |
|---|---|---|---|---|---|
| text: ms [M] | 74 | 94 | 111 | 132 | 185 |
| text: MB from the SSD [M] | 50 | 101 | 142 | 178 | 247 |
| code: ms [M] | 89 | 116 | 156 | 191 | 251 |
| code: MB from the SSD [M] | 106 | 207 | 298 | 369 | 500 |

These passes were measured in the morning. By part, with a faster version from noon, so do not subtract one table from the other: code, 4 threads, given words, no guessing, ms for the first token of a pass / each further one [M, the calmer of two runs; the other was up to 19% slower in some rows]:

| part | AVX-512 | AVX2 |
|---|---|---|
| experts, without the SSD | 16.6 / 6.0 | 25.4 / 12.1 |
| choosing experts ahead | 1.7 / 0.2 | 1.8 / 0.4 |
| linear layers | 18.9 / 2.0 | 20.5 / 3.2 |
| attention | 7.5 / 0.7 | 8.0 / 1.0 |
| mixing of the streams | 9.7 / 1.1 | 11.1 / 1.2 |
| n-gram table | 1.1 / 0.1 | 1.2 / 0.2 |
| output head | 7.7 / 0.5 | 8.4 / 1.2 |
| waiting for the SSD | 15.7 / 9.7 | 11.5 / 5.8 |
| sum | 78.9 / 20.3 | 87.9 / 25.1 |
| sum without the SSD | 63.2 / 10.6 | 76.4 / 19.3 |

- So a pass takes 53 ms + 10.6 per token without waiting (AVX2: 57 + 19.3). Section 1 was calculated with 57 + 12.5 (AVX2: 57 + 19), 4.5 ms per guess and 11.4 ms of waiting per token of code; the split gives 11.2 for a pass of 4 tokens.
- **With one token and AVX-512 the fixed matrices are at the limit of the RAM.** An earlier run had 53 ms for the kernels where a plain read worked out to about 42. Timed again with both in alternate passes of one run [M: 12 GB, nothing read from the SSD, 4 threads]: AVX-512, 1 token 35.4 against 34.5 ms (2% of a pass of 53.9), 4 tokens 41.4 against 33.8 (9% of 80.9); AVX2, 1 token 38.1 against 34.0 (7% of 58.0). Why the earlier numbers were worse is not known; the kernels were older and the plain read was not timed beside them. What is left is computing: K5 and K6 with AVX2 and 4 tokens get 39-41 GB/s, and from L2 only 48-51.
- Tried against the rest of the gap [M]: other prefetch distances (none 24-31% slower, 5 and 8 KB up to 21% slower for B8, 1 and 2 KB no better all in all); huge pages are in use on Linux already, and on Windows they need a right that only an administrator gives; uneven parts between threads cost about 1% of a pass, in B8 matrices of 272 rows.
- Of a pass outside the experts (39.4 ms, AVX-512, 1 token) 32.6 ms are matrices. The other 6.8 are waiting between threads, norms and steps of one thread, not split yet.
- **A trap in these numbers:** threads that waited for a layer's last reads were counted as computing, about 3 ms per token of text [M]. In the split above they were moved to the row of the SSD by hand; older splits hold them in the rows of the experts.
- **Not explained:** in a pass of code the threads stand still for 73 ms [M], a replay of the reads gives 35 [R].
- A further token reads as much from the SSD as the first. Its multiplications alone would take about 2.2 ms [C]; the rest is mostly experts from RAM.
- Long passes cost more per token from the fifth on: 77 / 87 / 105 / 165 / 255 / 442 / 843 ms for 1 / 2 / 4 / 8 / 16 / 32 / 64 tokens, an earlier version [M; RAM budget not noted].
- Load: 22 (text) and 11 (code) CPU seconds per 100 tokens, of which 8-10% compute nothing; 69 and 105 GB read per 1,000 tokens [M].

Fixed weights by part, MB per pass: linear layers 804 (query, key, value and gate 531, output 273), output head 417, mixing 372, attention 316, shared experts 88, routers 42, n-gram projection 42.
RAM at 5 GB, MB: experts 2,409 (1,803 places for 10,240 experts), linear layers 802, head 417, mixing 372, attention 316, shared experts and routers 131, states 126, attention memory 105, the rest about 300.

## 3. Closed ideas

Do not repeat these unless the last column has come true.

### SSD and expert cache

| Idea | Number that closed it | To open it again |
|---|---|---|
| Fetch the next fixed weights into the cache while waiting for the SSD | 8 MB save 1-7% of a layer for 7-14% more computing; at best a tenth of the wait on six machines [M] | a PC with a fast cache that holds a layer (42 MB), measured |
| Run the next layer on incomplete data to name its missing experts early | 91% named rightly, but too late to help [M] | names two or more layers ahead that are as good |
| The same all the time, one layer ahead | at 75% named -2 to +7%, a loss at 60% [C] | a cache for a whole layer and 90% named: -2 to +15% |
| Light tail: guesses run only with experts in RAM, exact one pass later | same choice as the exact run 98.6% (code) but 87.7% (text) at the first guess; it could hide 0.6-10.6 of 171 ms (code) and 1.6-2.6 of 80 (text) [M]. DDR5-5600, code: +20% at 3.5 GB/s, -6% at 7 [C]. Another calculation: +12-31% on DDR5-8000 at 7 GB/s for 23-28% more computing | only for code on DDR5 with an SSD up to 3.5 GB/s |
| Put tokens that share experts into one pass | 0-8% fewer reads; 82-83% of the misses serve one token only [R] | another model |
| Two answers in one pass | 89 MB per token instead of 57 [R] | nothing known |
| Prompt pieces of 8,192 instead of 2,048 tokens | 1.6 instead of 6.5 MB per token [C], but waiting is 4.5% of reading [M] | if less load is wanted for long texts |
| Name missing experts from signals of earlier layers | one layer ahead 22% found, 64% of them rightly; 58% found at 30% rightly [R] | a signal right in 90%; perfect: 62 to 77 tok/s for code on DDR5-8000 at 7 GB/s |
| Learned rules for what leaves the cache | the present rule reads 58 experts a token, perfect knowledge of the future 33 [R]; result of the learned rules [?] | knowledge of the next tokens, not of the past |
| Let the experts of wrong guesses leave the cache first | reads more: +0.7 / +1.6% (text / code) if they count half, +2.9 / +3.8% if they count nothing; 42-53% of them are used again in the very next pass [R] | - |
| Smaller lossless experts | 3-4%; the signs need 6.999 of 7 bits [R] | nothing: the weights are random |
| Experts as a base and differences | rows resemble each other by .085, shuffled ones by .081 [R] | another model |
| Do not read rows whose inner value is zero | 18-21% are zero, but a 4 KB page would be free in 0.06% of the cases [C] | nothing known |
| Prove that an expert of small weight cannot matter | 1% of the misses weigh under .04; the bound is 40 times too wide [R] | a much tighter bound |
| Exact check in long batches | stays at 62 MB per token up to 32 tokens [R] | guesses right for 100 tokens in a row |
| Output head or other fixed weights on the SSD, more room for experts | head: 11 MB per token saved, 6.5-13 spent; others: 1 MB costs .25-.4 and saves .03 [C] | nothing known |
| AVX2: the hottest experts expanded in RAM, the rest compact | about 3 ms per pass for text, under 1 for code, with more reads [C] | nothing known; from about 7 GB of RAM all are expanded anyway |
| AVX2: a form between compact and expanded for gate and up: the 256 codebook entries renumbered so that each is the xor of entries of five 16-byte tables, which one shuffle reads | 8% more bytes per matrix, 5% per expert; one input takes 28-31% less time in cache, 22-23% less out of RAM, four inputs 6% [M, test program, random weights, one thread]. In the engine about 3 of 115 ms per pass with 4 threads, minus the reads of 5% larger experts: under 2% [C]. Not possible for down: nine tables reach 495 of its 512 entries | a machine whose RAM holds nearly all experts and whose passes have one token |
| Choose guesses by what is in RAM | perfect knowledge is worth 0.03-1.3 ms per guess [R] | nothing known |
| Join reads, other order on disk, polling, registered buffers | under 3% each [exact figures ?]; reads are already 1.3 MB in one piece | many small reads |
| Compute experts in the order in which they arrive from the SSD; split their reads into 2-16 parts | about 1% and nothing: missing experts are asked for together and arrive together. A corrected replay explains 63 of the 73 ms that code waits per pass, mostly plain reads of experts known only after the router [R] | names of experts one or more layers earlier |
| Other constants for experts of 2.4 MB than those chosen with 1.3 MB: how far to guess, reading ahead, what a place is worth, pieces of a read | without a card at most +4% in one answer of four, none better in all of them [R], section 12; gate 10% | an SSD or a processor that shifts the balance much further |

### Fewer bytes per pass

| Idea | Number that closed it | To open it again |
|---|---|---|
| Entropy coding of the fixed weights | 9.9% smaller at best [R]; decoding 91-183 ms on 8-4 cores, a pass takes 42-46 [C] | a decoder below .4 cycles per weight on 8 cores (known: 1.42 per byte) |
| Simple packing: 57 MB (2.8%) by shifts and masks | time packed / plain for 1, 2, 4 tokens, 591 instead of 786 MB of bf16 from RAM, 4 threads, same bits: AVX2 1.32 / 1.22 / 1.13, AVX-512 .965 / 1.000 / .964, which is .2% of a pass [M, test program] | many cores on slow RAM (1.1% of a pass at most), or a need for 57 MB more room |
| Foretell the mixing matrices from each other | about 10 MB; neighbouring layers resemble each other by .04 [R] | nothing known |
| Exact head some words later | 18 instead of 16 ms for four words [M] | nothing known |
| Head: 4 of 6 bits first, the rest where needed | 0.24 ms saved with one token, slower from two on [M] | nothing known |
| Head: proof from the top bits | at 3 bits the bound is 15.9 (rotated 12.7), about 7 is needed [R]; with 64 directions 417 MB become 300 at temperature 1: 5% of a pass [C] | a tighter bound, or a new file format anyway |
| Head: 2 bits of all rows, then the best 256 exactly | the same word in 3,492 of 3,492 draws [R], but nothing guarantees it, like every statistical choice of rows | a proof |
| Compute words twice, with fewer bits first | saves 6.4 ms per pass and costs 7 [C] | nothing known |
| Use the small state of the linear layers | saves no bytes: 804 MB are matrices, not state | - |
| First layer from a table | 22 of 2,092 MB [C] | - |
| Bits by the router's weight of this use: an expert lies in a base (4.3 bits) and a refinement, read only where the weight counts | Quality holds, speed does not. The 8 weights are flat: .226 .160 .131 .114 .102 .094 .089 .084, so the small ones that make 20% of the squares are only 38% of the uses, and every use still needs the base. Calculated at its best +14 / +18% over the file with 6.0 bits (gate: +25%), section 11 | Weights that fall off steeply (two of eight carrying nearly all), or a base of 2 to 3 bits as good as one of 4.3 |
| Bits by the direction of the input: more for the columns or directions in which the inputs of a layer's experts are strong | At the very best .04 to .16 bits a weight by columns, .02 more beside feedback, .17 to .48 with a rotation of the layer, on texts not used for it; 1.0 was the gate, section 11 | A model whose expert inputs lie in few directions |
| 8-bit file: fixed weights in 6 bits instead of 8, or 4.3 bits for the experts of the layers that bear it | All fixed weights: KL .031 (gate .025). Head and shared experts alone pass with .024, but give 3 to 10% without a card (gate 15%). No layers carry the error: every five add .001 to .003, section 11 | Rounding with the publisher's weighting that halves the error of mixing and linear layers |
| Bits by the token: sure tokens from a pass with few bits, unsure ones again with 6.0 | What the earlier tokens leave behind spoils the later ones: KL .053 with 3.2 bits, .097 with 2.4, although the token itself is computed in 6.0 bits (.023 without; stop at .030), section 11 | States that do not carry the error on, or a model whose few-bit version is as near as .03 by itself |

What simple packing consists of, all lossless, MB per pass: bf16 in 12 bits (sign, 4 bits of exponent below the largest of 16 rows, 7 bits, and a list of the 0.01-0.04% that do not fit) 27.4; scales and minima of the 5-bit blocks in 6 bits 13.8; a last group of 4 instead of 16 rows in the mixing matrices 8.4; scales of the 8-bit blocks in 13 or 14 bits 7.4. Only the first was timed.

### Arithmetic

| Idea | Number that closed it | To open it again |
|---|---|---|
| Tables of partial sums | 13-21 products per instruction, plain ones give 32 (AVX-512: 26-43 against 64) [C] | processors with wider table lookups |
| Strassen, Winograd | a multiplication costs no more than an addition here | - |
| Check a product instead of computing it (Freivalds) | the check is cheap, but nobody supplies the product | - |
| Compute only the difference to the last token; leave out zero inputs | the bytes read stay the same; 1.2% of the inputs are zero [R] | - |
| AMX, ACE | no PC has them | PCs with ACE |
| Fewer threads than cores on a free machine | 13.3 / 14.0 instead of 13.5 / 13.1 tok/s [M]; helps beside other programs (9.4 to 11.9) and is built in | - |
| Results in blocks, gather, unaligned tables | [?] | - |

### Attention index

Each token scores every block of 4 tokens (128 + 4 bytes a block, 4 query heads) and looks at the best 512. What that costs, ms of the whole pass, at 5 GB with 4 threads, room for 1,048,576 tokens (98,000 and 1,000,000 stretched with noisy copies) [M: 80 passes of one token, 40 of three]:

| tokens in memory | 8,000 | 98,000 | 1,000,000 |
|---|---|---|---|
| AVX2, 1 token | 0.8 of 94 | 3.3 of 102 | 14.5 of 121 |
| AVX-512, 1 token | 0.7 of 85 | 3.1 of 95 | 13.0 of 111 |
| AVX2, 3 tokens | 1.8 of 170 | 8.4 of 195 | 36.6 of 235 |
| AVX-512, 3 tokens | 1.5 of 156 | 7.5 of 176 | 26.6 of 201 |

The idea: a safe upper bound of each block's score, so that only blocks that can still be among the best 512 are read, with exactly the same choice. Share of the index bytes read, bounds included, 1 / 3 tokens in the pass, real text of 60,000 to 80,000 tokens, AVX-512, one run AVX2 [R]:

| Idea | Number that closed it | To open it again |
|---|---|---|
| High 4 bits and the length of the rest first, then the rest | .67-.70 / .73-.76 | under .40 on real text of a million tokens; not possible here, .545 are always read |
| High 3 bits, then the 4th, then the rest | .65-.70 / .74-.78; with the best cells instead of high bits .64-.65 / .72-.73; more directions of the rest stored gain nothing | the same; .424 are always read |
| The first 32-96 of 128 values and the length of the rest | .98-1.03 / 1.00-1.03; the best directions stored besides 1.05-1.29 / 1.15-1.37 | - |
| Groups of 4 / 16 / 64 neighbours, centre and radius | 1.24-1.26 / 1.06 / 1.02: almost no group can be left out | under .40 on real text of a million tokens |
| The same with blocks sorted by likeness (2-means or nearest first) once per 4,096 blocks, groups of 16 / 64 | 1.06 / 1.02 of the sorted blocks: the radius is still .56-.66 of a key's length (up to .70 in a second run), by neighbours .60-.78. Per 16,384 blocks: not measured on real text, which was too short | the same |

- Knowing the final limit beforehand or taking it from the best bounds first makes a difference of at most .004: the bounds are too wide, not the limit too low.
- At .40 a million tokens would save at most about 8 of 111-121 ms per pass of one token [C].
- `tools/index_bounds.cpp` measures all this, except for best cells and the first values, on a real conversation and prints only figures. Keys of stretched conversations are noisy copies and say nothing about it.
- On real text of 1,254,495 tokens (992,351 in the memory, novels in Japanese and Python code) it is the same: .506 for one token and .547 for three with high bits, 1.01 to 1.21 with groups [R]. So it stays closed: about 6 of 80 ms, and only near a million tokens [C].
- Finding the blocks takes 12.4 of 81.7 ms there [M]. All threads are at it already; 11 layers with 33 MB each have to be read, and scoring alone, with all of it in the cache, takes 11 ms (on a machine that was not idle) [M]. So neither more threads nor fewer bytes alone could halve it.

### More tokens kept per pass

| Idea | Number that closed it | To open it again |
|---|---|---|
| Look-ahead block trained further | +1.4 points [M], +0.3 / +0.8% tok/s [measured or calculated: ?]; others got +4.8% tokens per pass [P] | a training that halves the KL |
| Learned correction behind the block | .50 to .60 and .62 to .65 on recordings [R]; why it did not hold in use [?] | it needs new knowledge: see "small matrix" |
| Look-ahead matrices with 3 bits; 16,384 words instead of 65,536 | 20 points and 2 points fewer right guesses [M] | - |
| Wider guess head, look-ahead at nearly full precision, a matrix per depth, 4-bit router copy | no gain; numbers [?] | - |
| Short form of the guess head | loses 28-39% of the words, .5% allowed [R] | - |
| Words to guess from chosen by the script of the conversation (Japanese) | first guesses right .577 instead of .559, tokens per pass +1.6% +- 2.1, speed 0.0% +- 2.1 on five Japanese texts [M: 8 texts of 200 tokens, 3 rounds, 5 GB, temperature 1, same tokens written]; 1-3% cannot be excluded | - |
| Separate small drafter | an untrained 0.6B model pays 2.96 nats per word, the model itself .35 [M]; as a second opinion 350 MB per guess [C] | a small drafter with a KL below 1 on text |
| DFlash2 as drafter for Qwen4, alone or as a second opinion | tokens kept per pass at temperature 1, 7 guesses: look-ahead block / DFlash2 / word by word the surer of both / the better of both known beforehand: code 3.78 / 3.58 / 3.87 / 4.21, rewriting 3.49 / 3.14 / 3.57 / 3.76, Japanese answers 2.39 / 2.34 / 2.47 / 2.65, story 1.93 / 1.81 / 1.98 / 2.08 [R: 8 replies, 2,000 places]. So +2 to 3% kept for 6.5 ms per pass and 240 MB of RAM [C] | a drafter that is right in 10% more of the places where the look-ahead block fails |
| DFlash2 for Muse Glimmer 1.5 30B, built | kept per pass at temperature 1, 14 guesses: code 5.3 to 7.1, Japanese answers 1.6 to 1.8, stories 1.5 to 1.7; greedy about the same [R: 9 replies]. Every pass reads 16 GB [C] | - |
| The same on the graphics card (5 layers, 1.7 GB there with its memory) | tok/s with the best number of guesses each time, on the processor -> there [C; cards of 163 / 216 / 269 / 562 GB/s, RAM 40 GB/s, kept words of the row above], code; talk; stories: 8 GB 10.8 -> 12.0; 4.5 -> 5.1; 4.3 -> 4.8. 12 GB 13.7 -> 15.7; 5.7 -> 6.7; 5.5 -> 6.3. 16 GB 22.9 -> 26.2; 11.1 -> 11.0; 11.1 -> 10.5, as layers of the model have to make room. 24 GB 40 -> 89; 32 -> 34; 32 -> 33 | users with cards of 24 GB who write code with it, or more words kept in talk than 1.6 to 1.8 |
| Keeping a guess that the big model holds for at least a times as likely as its best word, instead of only what is drawn | E4B, a = none / 0.7 / 0.5 / 0.3: stories 1.41 / 1.45 / 1.46 / 1.49 kept per pass, answers 1.76 / 1.87 / 1.89 / 1.95, code 2.55 / 2.74 / 2.75 / 2.82; over all 23.8 / 24.8 / 24.4 / 25.1 tokens per second [R: 16 prompts, one run each]. Replies to one question get a little more alike over 4 seeds (3 prompts) | a guesser whose wrong guesses are mostly good words |
| Training the guesser of Gemma 4 E4B further on Japanese | the kind of text matters more than the language: Japanese / English kept per pass, stories 1.38 / 1.53, answers 1.60 / 1.89, mails 1.79 / 2.12 [R: 6 orders, 2 seeds, 400 tokens]; the mark set before was +0.4 | a guesser that is much better in English |
| Other ways to more tokens per pass with E4B | 2 or 3 guesses for one place: 0%, the second is right in about 13% [C from 12 recorded replies]; always 1, 2, 3 or 4 guesses instead of a measured number: at most +3% [R]; drawing the guess at 0.6 of the temperature: +1.3% kept [R: 8 prompts]; leaving out the half of the feed-forward neurons with the smallest gates: KL 0.47 per word [R: 1 text of 412 places] | - |
| The helper that Google publishes for its 4-bit files (-it-qat-q4_0-unquantized-assistant) instead of the general one (-it-assistant), taken | tokens kept per pass with 3 guesses, the same texts: E4B 2 to 11% more on 8 of 8, 12B 8 to 24% more on 4 of 4 [R] | - |
| Trees of guesses for Gemma 4 E4B with that helper | kept per pass at temperature 1 under recursive rejection, chain of 1 / 2 / 3 / 4 / 8, then the best tree of 8 / 16 / 32 / 64 words: stories 1.42 / 1.58 / 1.65 / 1.68 / 1.70, 1.90 / 2.03 / 2.16 / 2.27; talk 1.56 / 1.89 / 2.10 / 2.23 / 2.43, 2.50 / 2.71 / 2.88 / 3.03; code 1.75 / 2.33 / 2.78 / 3.13 / 3.90, 3.90 / 4.21 / 4.48 / 4.70. Best shape in words per depth, 16: stories 6/5/4/1, talk 4/3/4/1/1/1/1/1, code 2/3/4/3/1/1/1/1 [C from recorded probabilities, 9 own texts of 500 words; shapes picked on the same texts]. Real runs with a chain of 3: stories 1.60, code 2.59 [R], so the record is 3 to 7% too kind | a card where 16 words in a pass cost little more than 4 |
| The same for Gemma 4 31B | with its helper, one own answer: chain 1.64 / 2.07 / 2.36 / 2.56 / 2.84, tree 2.85 / 2.98 / 3.06 / 3.12 [C, 491 places]; the real run with 4 guesses kept 2.63 [R]. With E4B as the guesser, 8 texts of the 26B, chain of 4 / 8, tree of 64: stories 2.09 / 2.20, 3.28; talk 2.57 / 2.95, 4.33; code 3.90 / 5.87, 7.20 [C]. The first record said 1.38 where the run kept 2.63: it had not told the engine which words had come up (Model::notice), and quick_head looks for guesses only among groups of words that have; E4B's helper has groups of its own and was not touched | texts of its own of more kinds |
| More guesses in a row for Gemma 4 31B (q4_0) with its helper | kept per pass at temperature 1, chain of 4 / 6 / 8: over 9 texts of the 26B stories 1.84 / 1.88 / 1.88, talk 2.23 / 2.35 / 2.38, code 3.97 / 4.89 / 5.50; over the 31B's own talk 2.04 / 2.10 / 2.12, code 3.65 / 4.36 / 4.84 [C, 400 and 300 places a text]. Real runs with 6 on its own texts: talk 2.41, code 4.65 [R: one of 300 words each] | a measured number of guesses: 8 for code, 3 to 4 for stories |
| Leaving the 31B early: its first layers on the card guess on alone, the rest checks several words at once | share of the final distribution that an exit after layer 45 / 48 / 52 / 56 of 60 keeps at temperature 1: as it is 0.095 / 0.122 / 0.220 / 0.335; with a full map fitted by ridge regression 0.352 / 0.421 / 0.469 / 0.589 [C from the real states, 4,104 places, each prompt judged by a map that never saw it]. After 45 that keeps 1.57 words with 8 ahead, the small helper more than 2.5 with 4. It would have paid from about .85. The map saw 5,500 places and is fitted by squares, so its numbers are a lower bound; one trained on the words themselves was not tried | an exit that was trained with the model |
| Words kept by Gemma 4 26B A4B with the general helper | always 1 / 2 / 3 guesses at temperature 1: stories 1.38 / 1.52 / 1.57, talk 1.47 / 1.68 / 1.77, code 1.75 / 2.26 / 2.66 [R: 9 replies of 400 words] | the helper for the 4-bit files, not measured there |
| The model itself with fewer bits or only experts in RAM | 45-69 ms per guess [M] | - |
| Other rules for accepting a guess | at most 2.5% [M]; on recordings .446 instead of .434 and .781 instead of .777 [R]; block verification not measured, the text would depend on the guesses | - |
| Trees, a second candidate | right in 11 / 5.5% [R]: +0.2 tokens for +7% time | - |
| MoE-Spec | changes the result; number [?] | - |
| More copying from the conversation | an earlier place is right in 5% of the misses; mixing it in costs 3 points [R] | - |
| Copying in passes of 31 instead of 15 | Python +17%, but HTML -5% [measured or simulated: ?]; 63 MB more RAM and a third copy of the state | a way to know beforehand which text gains |
| Stay at the row that is being copied, and price the guesses of copies apart | copies better, 10.8 -> 13.8 tokens per pass, but not faster at 5 GB: copying +2 / +1%, code +4 / -7% (temperature 0 / 1, 60 tokens), rewrites of 200 tokens +3 to -10%. The bytes per token do not fall (135 -> 138 MB), and passes of 13-16 tokens wait 408-435 ms for the SSD [M] | more RAM, or fewer reads in long passes |
| Write later parts of the answer ahead | agreement .73 with a 0.6B model [M], .8-.9 needed [C] | .90 with the large model |
| Start the next word early: a trained map names it in the middle of the pass, and its own pass begins at once | right names at layer 13 / 17 / 20 / 23: .126 / .121 / .134 / .136 of all places, and no share of the places reaches .90; the look-ahead block has .703 there [M: 9,339 words of 16 replies, judged on replies not used for training; layers 26 and 36 are still being checked]. Needed at layer 20: .95 of all, or .97 at 70% of the places. That would bring +10-25 / +5-16% (text / code), not the +24-26% of an earlier figure, because the second pass has to guess without the final state of the word before it [C] | names right in .95 by layer 20; [2605.01106](https://arxiv.org/abs/2605.01106) never got half-depth guesses accepted either |
| Drop lost guesses inside the pass | +1-5% if all are found after half the layers, about 0 if 5% of the names are wrong [C] | the names that the row above lacks |
| Better choice of how many to guess | best possible stopping with the same chances +0.4% [R]; knowing every result beforehand +14-20% [C] | better chances: see "weighing guesses" |
| Run the first layers before the first guess | four layers cost 5% of a pass, so 20 points would be needed [C] | - |

## 4. What is open, and which number decides

Nothing at 5 GB: every idea that was measured or calculated so far stands above. Two results closed the last open items on 26 December:

- **Small matrix in front of the guess head:** -0.1 (text) and -0.6 points (code) of right guesses on replies that were not used for training, at best +0.5 / +0.3 as rank 128 [M: 9,339 words, 4,000 per fit]. A matrix fitted to 30,128 words gained 1.5 points, which made the engine .3-.8% faster.
- **Weighing guesses by how often such guesses are right** is in the engine since cd70706: text +7%, code and copying unchanged in replies of 60 tokens at temperature 0 [M]. Whether guessing pays is judged only after 16 guesses; judged after one, code lost 24%.

## 5. Two rounds on the foundations (26 December, evening)

A group of nine asked again whether 100 tok/s can be had for new text, for Qwen4 and for GLM-5.3-Flash, at 5 GB on an ordinary PC (DDR5-5600, 8 cores, SSD of 7 GB/s). Everything here is [C] or [R] unless marked. Uncertainty -30 / +15% for Qwen4, +-50% for GLM.

**Result.** With every weight unchanged new text and code end at about 40 to 50. No exact way to 100 was found. GLM ends at 2 to 3 for new text: 16.75 G weights per word and about 5.5 GB from the SSD for a word by itself. Its arithmetic is not the lock (its 2-bit kind had been left out of the kernels that unpack once); the bytes are.

| Idea | Outcome | What would open it again |
|---|---|---|
| Rewriting in passes of 256 rows with an exact way back | 48 -> 73 -> 89 tok/s on 102 real edits; being built, see plans/long-copying.md | - |
| Drafter learned during the answer (arXiv 2612.35758) | [M] behind the look-ahead block +2.6 (text) / +0.8 points (code) on 15,898 places, +4 needed; alone .22 / .36 | a model without a look-ahead block, right in .45 alone |
| Draw first, repair a long draft until nothing changes | one wrong word changes 1.7 to 2.3 later ones | below 1 |
| Several drafting levels, showing a draft before it is proven | 39 / 51 at best; bearable only from .986 right | - |
| Parts of the answer written side by side by the exact model | the SSD alone forbids it at 7 GB/s | a dependence below .007 nats per word and two SSDs of 14 GB/s |
| A cheap law with a guarantee instead of the exact one | [P] 99.96% of the words change some choice of experts | - |
| Judging a stretch as a whole | +1 to +14% on copies only, nothing at temperature 0 | - |
| Scouts: a quarter of a 256-row pass one layer ahead | [M] SSD idle 28 / 48%, threads wait 37 / 20% (AVX-512 / AVX2); only for passes of 256 | after step 2 of the plan |
| Common part of experts, sharing neurons, tables, Strassen | .005 of 3.06 bits; no gain | - |
| Letting the model write only the changes of a file | [P] 2 to 11 points fewer solved tasks in all seven comparisons found: lowers quality | a model trained for it |
| Accepting wrong guesses within a budget | gains at most the distance spent; [P] longer answers, worse scores | - |

**A new yardstick (research only).** "Exact" has meant equal to our 2-bit file. That file is itself a copy at a published KL of about .093 per word from the original (the removal of refusals adds .036). A format made from the original could be nearer to it and smaller: at equal predicted distance the fixed weights take 3.4 to 5.5 bits (now 7.2) and the experts 2.8 to 3.1 (now 3.3), which gives 49-57 (text) / 56-63 (code) with all planned pieces against 38 / 42. 100 would need about 1.6 bits everywhere, at a KL of .5 to 1.7. Nothing of this is measured yet; the first number is the distance of today's file for each kind of text.

**What reaches 100 without a GPU [P]:** only models with about 0.6 to 1.9 G active weights, such as Maple-Preview (20 G weights, 1.18 G active, ternary; 64 tok/s on an Intel N100). None equals Qwen4-35B-A3B, and none has a published measurement in Japanese.

**Correction:** the fixed weights are 2,080 MB, but only about 110 MB of them are bf16.

## 6. Experts in our own weights: stopped at the gate (27 December) [M]

**Rule, fixed before the numbers:** layers 0-7 made from the original with gate and up in 3 bits, down in 4 ("334"); distance (KL per word) to the original, ours minus today's, paired over the 44 documents that nobody had picked. Passed if (1) all four kinds of text, each weighing alike, are nearer by at least 2 standard errors and (2) no kind is farther by more than one of its own.
**Result: (1) 1.99, not 2; (2) met. Not passed.**

| Layers 0-7, KL ours / today, difference +- standard error | Japanese (8) | English (8) | chat (8) | code (20) | each kind alike |
|---|---|---|---|---|---|
| maker before the repair | .958, -.0048 +- .0024 | .977, -.0016 +- .0010 | 1.007, +.0005 +- .0012 | 1.046, +.0018 +- .0016 | .997, -.0010 +- .0008 |
| repaired: each word counts by the share of its output, 600 beginnings more | .960, -.0046 +- .0014 | .971, -.0021 +- .0024 | .975, -.0016 +- .0028 | 1.003, +.0001 +- .0012 | .977, -.0020 +- .0010 |

- An expert's error fell to .32-.46 of today's, but the distance of the whole model only by 2%. A layer takes 345 MB instead of 321, so speed can come only from later layers with down in 3 bits. A pack with layers 0-14 (8-14 chosen by expert) wrote at 14.2 / 14.7 tok/s after 15.0 / 14.7 (AVX2, text) and 18.6 / 18.2 after 18.6 / 16.9 (code): no gain shown; prompts were read 6-18% faster.
- Two traps: the beginnings had first been drawn from the test documents too (16 of the 44 were hit; found before the run), and 16 code documents alone could not tell .003 from chance.
- **To take it up again:** the same pack on NEW documents only, at least 12 of each kind, both bounds as above and final; then the 32 other layers and their own test, for a calculated 5-8% speed. Maker: claude/team-models 989019f; the engine that reads experts of different kinds in one layer: 0d8058d with 47cc46d, not in main; documents: claude/team-storage bfd0a50.

## 7. Several parts of one answer at once: works, does not pay (27 December) [M]

- Four conversations run through the model in one pass, with the same ids and logits as each alone (S = 1, 2, 3, 4, 8; AVX2, AVX-VNNI, AVX-512), and hand their places on. Prose from memory, eight parts of 160 words, 5 GB, one round: profiles 8.35 -> 20.47 tok/s (AVX2), 10.88 -> 22.08 (AVX-512); sections 11.10 -> 15.42 (AVX2). Unrelated texts and code gain little.
- In the chat, for the same facts about four persons after a search, it was SLOWER, from the results to the end: 35.0 -> 51.5 s with short pages and 5 items, 64.6 -> 80.8 s with long pages and 10 items, although less was written (388 against 505 tokens, 680 against 891). Only the first word came sooner with long pages, after 9.3 instead of 19.5 s.
- Why: every part reads a beginning of its own (some 400 tokens, 7 s), and an ordinary answer writes such lists at 16.7 tok/s as its guesses copy from the results; parts written together go without guesses and came to 13.
- Quality, judged blind on 13 pairs: 6 better, 4 worse, 3 alike, but persons were mixed up more often where one page tells of all. Chapters that do not know of each other were not tried: they would repeat and contradict each other.
- Not in main. To take it up again: d76b82c (engine) and the parts of the chat behind the option `parts` on claude/team-compute up to 5fd4fe0; it needs beginnings that are read together, and guesses for all of them.

## 8. Where the engine differs from the makers' own (27 December) [M]

Compared line by line with `modeling_qwen4_moe.py` of transformers 5.27.1, and in long runs: `tests/reference/qwen4.py` puts a tiny random model into both. With our rounding of the attention memory put into the reference, too, both choose the same best token at all of 3000 positions, for passes of 7, 100 and 256 tokens. The tokens of 403 texts are those of the makers' tokenizer, and the hash factors and table sizes of the n-grams those that follow from their seed.

What differs on purpose or for lack of memory:
- **The index of the sparse layers is in 8 bits**, theirs in floats. It counts from 2048 tokens on. The real 2-bit model, 5000 tokens of text and code: 2.07 of 512 blocks are others than with floats, 1.51 with an exact query, 1.25 if the key is rounded only once, too. This changes what comes out no more than a change of the input by a millionth does:

  | against an exact index, 2952 places | KL | another best token | loss |
  |---|---|---|---|
  | index as it is | 0.0153 | 5.5% | -0.004 +- 0.004 |
  | exact query, key rounded once | 0.0159 | 5.4% | 0.000 |
  | exact index, input times 1.000001 | 0.0191 | 5.8% | +0.001 +- 0.005 |

  So more exact keys would cost memory (370 MB for a million tokens in 16 bits) and bring nothing that can be measured. With the tiny random model it looks worse than it is (KL 0.001, 3% other tokens), as its blocks are all nearly equally good.
- **The inputs of the packed matrices are rounded to 8 bits**, as in llama.cpp. Real model, the first 1200 tokens of the same text, against the kernels `exact`: KL 0.018, another best token at 5.5% of the places, loss -0.001 +- 0.006. An input times 1.000001 or 0.999999 does as much: KL 0.016 and 0.017, 5.3% and 6.2%.
- **gpt-oss 20B makes much of little.** On a log of 1024 tokens it parts from llama.cpp by KL 0.26, the best token is the same at 860 places. llama.cpp parts from itself as much: 0.19 (862) without flash attention, 0.19 (872) without its repacked weights, 0.23 (856) in batches of 32 instead of 256. Our `exact` kernels are as far from ours (0.28) as from theirs (0.27). The loss is the same: 6.110 against 6.135, +- 0.039. On 363 tokens of a Japanese chat the KL is 0.021. So it is rounding, and a greedy text of it says little.
- **Keys and values are in 8 bits**, one scale for 256 numbers, theirs in 16. Tiny model: KL 0.0001, another best token at 0.4% of the places.
- **A full context drops the blocks that were looked at least** and moves the others together; theirs keeps everything. Tiny model, 3000 tokens with room for 2048: KL 0.017.
- **The chat text** has the effort, the functions and what we tell the model in one system message, theirs has a message of its own for the effort and the functions. When the model searches was measured with ours.

Not compared: pictures, the guesses of the look-ahead layer (the model checks them), the real model against the makers' program.

## 9. An 8-bit file of the main model at 5 GB: nothing left in its reads (27 December)

612 places for experts of 3.34 MB beside 2.55 GB of fixed weights; 402 MB read a token for text, 354 for code, half of the time waiting [M]. Replays use the choices of the 2-bit file; speeds are for SSDs of 0.5 / 1 / 3 GB/s.

- Longer guesses read more: with 73% right 394 MB a token without guesses, 423 / 459 / 509 with 1 / 2 / 3; with 87% right 394, 387, 395, 400 [R]. The decoder chooses by measured time already.
- Lossless packing: 7.6 of 8 bits a number even if row, column and scale of the block are known, 7.5% of the bytes at the very best [M, 132 matrices]. A coder of 32 streams unpacks 1.15 (AVX2) and 1.74 GB/s a core (AVX-512) [M] and costs 29 to 97 ms a token more than it saves; scales in a byte save 2.6% of the bytes [C].
- Reading only the rows a pass needs: it needs all of them.
- Fixed weights on the SSD: 100 MB more places save 11 MB a token, 100 MB fetched in every pass cost about 57 [R].
- Naming experts before the attention with a lead of 1.15 instead of 1.3: calculated 0 / +2 / +5% together with naming them in the layer before. The lead alone, 2-bit file with 642 and 1,906 places, 4 threads: 0 to 4% faster, 2% in the mean of runs that differ by up to 9%, for 7 to 11% more read [M].
- The cache counts the last 128 tokens .15 instead of .3: 3% fewer reads at 612 places, 1% at 1,850, where two texts of six get 1% worse [R]. One memory with a half life of 50 or 100 tokens reads 8 to 38% more, perfect knowledge of the future 41 to 46% less [R].
- To open it again: more places. 6 instead of 5 GB of RAM read about a quarter less [R].

## 10. The first word, and what goes to the graphics card and back

Measured with the pack of 2 bits, `--ram 5`, 4 cores with AVX-512, a server with an Obsidian vault [M].

- The first question with notes, once for each installation or new wording of the functions: 2,048 + 111 tokens (21-24 s) before the 41 of the question. They are now read at the start, as those of the web alone were: 2.6 s to the end of the question instead of 24.4. The start itself takes 24 s longer that one time.
- The beginning and the question in one pass would save 3 of these 24 s. It is left for thinking, own rules and notes alone: the state has to be saved in the middle of a pass.
- The first order for the notes after a story, when the story began without the functions of the notes: 21-25 s to the first word. 14.4-15.7 s of them read 1,420 tokens, nearly all of them the functions, 1.9 s ask whether it is an order, 2.1 s read the result, about 3 s write the call. Of the reading, 0.6-1.4 s wait for the SSD; two thirds of the processor's time are the products of matrices. A story that begins with these functions, closed for it, brought it to 7-9 s (one run each), but 5 of 20 such stories ended in a loop, 0 of 20 without: not built in.
- Writing with AVX2: 10.0-10.7 tok/s for a story, 9.7-10.2 with thinking. Of 94-103 ms per token 17 (29 with thinking) wait for the SSD, 44-58 are the experts with that waiting, 15-19 the linear attention.
- On the software card, 1,622 places for experts, per token written: 37 lists of commands, 66 MB of experts to the card (50 of them), 0.12 MB of other data there, 3.2 MB back, 0.02 MB of attention memory. Each layer that misses an expert stops the list and starts another one.
- Fetching for the next layers at a stop does not pay. Replay of a story and of one with thinking (400 tokens each, 2.9 tokens kept and 4.1 rows a pass, 740 different experts), what a layer ahead needs guessed by its own router from the state before the experts of this one, 3,200 places in RAM, per pass [R]:

| places on the card | stops / to the card / from the SSD now | one layer ahead, lead 1.3 | lead 1.1 | next layer known perfectly |
|---|---|---|---|---|
| 1,622 | 37.4 / 198 / 29.5 | 36.5 / 207 / 31.4 | 34.9 / 248 / 39.7 | 19.8 / 200 / 29.5 |
| 2,400 | 33.7 / 116 / 18.9 | 32.5 / 121 / 19.9 | 30.7 / 144 / 24.9 | 18.4 / 116 / 18.8 |
| 2,900 | 31.0 / 86 / 14.6 | 29.7 / 90 / 15.2 | 27.9 / 106 / 18.2 | 17.5 / 86 / 14.6 |
| 4,400 | 21.2 / 37 / 9.2 | 20.3 / 39 / 9.3 | 19.1 / 45 / 9.5 | 13.4 / 37 / 9.2 |

- A pass on a card with 8 GB and PCIe 3 x16, calculated, no card was measured [C]. Assumed: 6.4 GB for us, so 2,670 places (32 stops, 99 experts up, 16.5 from the SSD, between the lines above); 12 GB/s over PCIe, 20 GB/s for the copy in RAM, SSD 2.6 GB/s, 0.1 ms a stop, 448 GB/s of memory on the card, of which half is reached, nothing at the same time. PCIe 11.0 ms, copy in RAM 6.6, SSD 8.4, stops 3.3, card 13.9 for 3.1 GB of weights, guesses 1.2: 44 ms, 15 a token, 65 tok/s. If the card reaches a sixth of its memory's speed, 72 ms and 40 tok/s. 100 tok/s need 29 ms.
- Built: the card fetches experts straight out of the RAM cache (VK_EXT_external_memory_host, pieces of 64 MB of the cache, locked when first used; nothing is added to the RAM budget). Without that extension, or when the driver refuses, they are copied as before. So they are if a trial at the start loses the card or brings other bytes, or one of the first 8 experts, compared before use, differs. The locked part is part of the cache and so within the limit; another limit means a new start, which gives all of it back. Software card, 48 tokens read and 24 written: 119 of 4,927 experts still copied, same ids [M]. The copy was 6.6 ms of the 44: 38 ms a pass, 76 tok/s, 45 if the card reaches a sixth of its memory's speed [C].
- A pass is 93 stages with 1,020 barriers and 1,910 steps [M]. After a stop the card goes through all that the list still holds, as steps that do nothing. On a card so fast that a list takes the whole pass, the 27 stops counted on the software card (1,622 places) make that about 13,000 barriers and 24,000 steps a pass [C]; at 1 and 0.3 microseconds, which are assumed, 20 ms that the 44 above leave out. Now a list is 2 * sqrt(stages per stop) long: 37 lists for 27 stops, 223 barriers and 600 steps for nothing, same ids [M], 1.4 ms with the lists that are more [C]. Half as long: 80 lists, 101 steps; twice as long: 29 lists, 2,212 steps [M]. The steps that are needed cost 1.6 ms by the same assumption, also not in the 44: with all of it, and without the copy in RAM, about 41 ms a pass, 71 tok/s, where it was 66 ms and 44 [C].
- That is so even if stops cost more than thought. The table above with 1.38 lists a stop, each 0.1 / 0.2 / 0.5 ms (guessed), 0.11 ms for an expert to the card and 0.51 for one from the SSD, 2,900 places, change per pass [C]: lead 1.3 +0.5 / +0.4 / -0.2 ms, lead 1.1 +3.6 / +3.1 / +1.9; if the next layer were known perfectly -2.1 / -3.9 / -9.5.
- What a real card does is told by a line in the log after each answer written there, and on the page about the load: lists, stops, ms computed by the card's own clock, around its lists, waiting for the SSD, experts and where from.
- Arithmetic is not what holds the card up. Instructions per weight in the inner loop, as the open AMD driver compiles them for an RX 6600 (it does so without a card) [M], inputs at a time in brackets: D3 3.7 (1), Y3 4.0 (1), N4 8.0 (1), K5 2.8 / 5.1 (1 / 4), K6 3.1 / 5.7, B8 1.3 / 2.8. That is 4 to 5 ms a pass on an RTX 3060 Ti, RTX 4060 or RX 6600, where reading the weights takes 8 to 27 [C]. An invocation now does four rows with up to 4 inputs and reads the inputs once for them, and N4 has a table of two codes: N4 3.3, K5 1.7 / 3.3, K6 1.8 / 3.9, B8 0.5 / 1.4, words read for K5, K6 and B8 with 4 inputs 60 to 67% fewer [M]. Less work for the card, hardly more speed.
- Sending guessed experts over the copy queue while the card computes, replayed with arrival times (the two texts, 2,670 places, a guess known 0.1 ms after its layer chose, a stop 0.14 ms, speeds assumed) [R, C]. ms a pass on PCIe 3 / 4 with an SSD of 2.6 GB/s, then with 5; experts from the SSD; MB over the bus:

| | 3, 2.6 | 4, 2.6 | 3, 5 | 4, 5 | SSD | bus |
|---|---|---|---|---|---|---|
| before: the bus waits for the SSD | 40.5 | 35.0 | 36.5 | 31.0 | 16.3 | 132 |
| built: what lies in RAM goes at once in a list of its own, if it is two or more | 38.0 | 34.0 | 34.7 | 30.1 | 16.3 | 132 |
| each goes as soon as it can (lists for that not counted) | 36.8 | 33.0 | 33.6 | 29.1 | 16.3 | 132 |
| and guesses that lie in RAM, lead 1.0 | 33.6 | 30.9 | 29.9 | 26.9 | 16.4 | 195-204 |
| and those on the SSD that are right in 60% | 33.2 | 30.4 | 29.7 | 26.6 | 17.0-17.3 | 196-205 |

  Built, software card, 1,622 places: 49.0 instead of 45.3 lists a pass, the same stops, experts and reading, same ids [M]. The guesses need a list for each layer, or the card must not see what has come: 4 ms, which is all they bring. Of guesses that lie on the SSD 64% are right from a lead of 1.4, two layers ahead never more than 39%.
- Lossless packing on the bus: one fixed table for each kind of byte of a matrix leaves 96.3% of an expert (one of each layer) [M]: codes 96-98%, signs 100%, scales 72-88%. At most 0.4 of 11 ms.
- What stays on the card and in RAM: today's rule (lately, with an age of 8 tokens, plus 0.3 of often, with 128, more for layers that come soon) is as good as rules without the future get. Replay of the two texts after each other, 3,200 places in RAM, per pass [R]; ms are the parts that depend on it (bus, SSD, stops; PCIe 3, 2.6 GB/s) [C]:

| | 2,670 places (8 GB): to the card / of them from the SSD / ms | 4,400 places (12 GB) |
|---|---|---|
| today | 97.9 / 16.5 / 23.7 | 37.1 / 9.3 / 11.8 |
| if the future were known | 50.4 / 9.8 / 13.9 | 17.0 / 9.2 / 8.2 |
| ages of 20 and 256, 0.1 of often | 95.4 / 16.3 / 23.3 | 36.9 / 9.3 / 11.7 |
| last use only | 107.9 / 17.1 / 25.2 | 41.3 / 9.3 / 12.4 |
| number of uses only | 126.2 / 19.0 / 28.4 | 47.9 / 9.3 / 13.4 |
| room for each layer of its own | 109.5 / 16.5 / 25.0 | 40.3 / 9.3 / 12.2 |
| uses by the prompt not counted | 98.0 / 16.7 / 23.8 | 37.3 / 9.3 / 11.8 |

  The other order of the texts says the same. 160 settings of the two ages and shares, and weights learnt from the last 32 passes, each chosen on one text and tried on the other: +-1%; chosen on the text itself at most 2%. With 12 GB almost all that is still read from the SSD is needed for the first time, which no rule avoids.
- How far to guess with a card. The program learns what a longer pass costs from the passes it has just timed, so with a card it goes by the card. Replay: six answers of the app without thinking (two stories, two of plain talk, two of code, 362 to 449 tokens), 8 guesses recorded at every place with their sureness and the experts of each, wrong ones too; 2,670 places, 3,200 in RAM, warmed up with two other answers [R]. Times calculated: 11 ms a pass, 0.15 a token in it, 0.39 a guess, 0.006 an expert used, 0.138 a stop, SSD 2.6 GB/s [C]. Guessed / kept a pass / tok/s:

| PCIe 3 | story | talk | code |
|---|---|---|---|
| no guess | 0 / 1.00 / 47.8 | 0 / 1.00 / 49.7 | 0 / 1.00 / 38.2 |
| always 1 | 1.00 / 1.44 / 54.4 | 1.00 / 1.62 / 62.0 | 1.00 / 1.86 / 49.5 |
| always 2 | 1.99 / 1.58 / 52.6 | 1.99 / 1.95 / 63.9 | 1.99 / 2.57 / 54.6 |
| always 3 | 2.99 / 1.63 / 49.0 | 2.98 / 2.12 / 62.0 | 2.99 / 3.15 / 56.8 |
| always 4 / 5 / 6 / 7 / 8, tok/s | 45.6 / 42.7 / 39.8 / 37.5 / 35.4 | 59.2 / 55.5 / 52.0 / 48.6 / 45.8 | 55.8 / 55.4 / 53.7 / 51.6 / 48.4 |
| while all so far are right with 0.3 | 0.94 / 1.49 / 57.0 | 1.92 / 2.11 / 68.5 | 4.46 / 3.97 / 59.3 |
| with 0.4 | 0.69 / 1.41 / 56.6 | 1.48 / 1.96 / 68.2 | 3.48 / 3.61 / 60.0 |
| today | 0.82 / 1.44 / 56.0 | 1.41 / 1.92 / 68.0 | 5.29 / 3.90 / 55.8 |
| if the right ones were known | 0.65 / 1.65 / 65.0 | 1.32 / 2.32 / 80.5 | 3.22 / 4.22 / 68.3 |

  PCIe 4, today / 0.3 / 0.4: story 60.4 / 61.6 / 60.9, talk 76.1 / 76.3 / 75.4, code 65.8 / 69.8 / 70.2. With other costs (0.2 to 0.8 ms a guess, 0.05 to 0.5 a token) 0.3 changes stories and talk by -1 to +2%, code by +2 to +13%: only for code does today's choice go too far, as the line through the timed passes makes a further token look cheaper than the experts it brings. Not built: the gain is in one kind of three.
- Reading a long text on the card, layer by layer instead of slice by slice (31 December). Every layer takes the whole piece, up to 2,048 tokens, in slices of 64, those of the attention memory of 16; between two layers the streams of all tokens wait on the card (a thirty-second of what experts could have), and an expert comes once for the piece. Different experts of a layer, of 256, mean of four texts (Japanese, English, code, output of tools) [M]:

| tokens | 16 | 64 | 100 | 200 | 300 | 500 | 1,000 | 2,048 |
|---|---|---|---|---|---|---|---|---|
| experts | 44 | 90 | 108 | 139 | 156 | 174 | 198 | 218 |

  Seconds, SSD of 2.6 GB/s, PCIe 3, a card that reaches half of 448 GB/s, what RAM and card hold already taken off; from "all at the same time" to "one after the other" [C, no card measured]. 4 cores with AVX-512: measured in 2 bits [M], guessed in 8. 8 cores with AVX2: a third of the 4 here [C]:

| tokens | 2 bits: 4 cores / 8 cores / card | 8 bits: 4 cores / 8 cores / card |
|---|---|---|
| 100 | 1.3 / 1.2 / 0.4-0.5 | 4.4 / 4.4 / 3.0-3.2 |
| 300 | 3.1 / 2.1 / 0.6-0.9 | 6.7 / 6.7 / 5.1-5.6 |
| 1,000 | 9.5 / 5.6 / 1.2-2.2 | 10.6 / 9.0 / 7.3-8.9 |
| 2,048 | 18.9 / 11.3 / 2.1-3.8 | 20.8 / 12.5 / 8.8-12.1 |

  At a sixth of the 448 GB/s instead, 1,000 tokens take 2.8 to 3.8 s in 2 bits and 7.3 to 11.9 in 8, 2,048 take 5.5 to 7.2 and 9.5 to 18.2: in 8 bits 8 cores can then be faster, and `reading` goes on choosing by the clock. Slices one after the other would send 88,000 experts over the bus in 2 bits and 234,000 in 8 [R].
  Most of the time on the card goes into reading weights. For 2,048 tokens in 2 bits, GB: 731 with slices of 16 and 8 inputs in a reading of the weights, 519 with 16 inputs, 382 with slices of 64 besides [R]; that is 41% less time at a sixth of the 448 GB/s, 33% at a half [C]. In 8 bits 1,287, 1,033 and 684. An expert that more than 16 of the 64 tokens chose is read once for each 16. The open AMD driver keeps all sums of 16 inputs in registers (RX 6600, RX 7600), with no more instructions for each input than with 8 [M]. The room for vectors on the card grows by 13 MB, what waits between the layers by 17 for 2,048 tokens. The software card, which arithmetic holds up and not its memory, takes as long as before: 340 s for 250 tokens, 326 with slices of 16 [M].
  Built, software card, the real model in 2 bits, 250 tokens: all logits have the bits of the scalar kernels, the 6,501 experts came once each [M]. While a layer computes, those of the next are read that were used most: replay, 73% of these are right with 100 tokens, 84% with 300, 88% with 2,048 [R].
  Cards that share the RAM (not built) [C]: only reading could gain. An answer is held up by the RAM, which both share, and the card's part would be the same. 2,048 tokens in 2 bits, 382 GB at 45 to 63 GB/s: 6 to 9 s with 12 units of a Radeon 780M, 6 to 9 with 96 of an Iris Xe if its arithmetic keeps up, 10 to 20 with 32 of a UHD 770, against 19 s with 4 cores and 11 with 8. Matrices and experts have to lie in the RAM once, for the processor and the card: both read the same layouts, and the card can take in memory of the PC (VK_EXT_external_memory_host, as for loading).
  Other models with experts, whose experts of a long text the processor computes today if they do not all fit on the card [C]. 2,048 tokens, 6.4 GB of the card, 4 GB of experts in RAM, SSD of 2.6 GB/s, bus of 12; "from all at once to one after the other"; the processor as its kernels ran with random weights, 440 G weights a second with 4 cores [M], 8 cores guessed from that. gpt-oss: recorded choices of 1,900 tokens, repeated up to 2,048; Gemma: sizes from the published shape, choices guessed from those of Qwen4:

| seconds | today, 4 cores / 8 cores | layer by layer on the card |
|---|---|---|
| Gemma 4 26B, half of 448 GB/s | 7.3-10.0 / 4.6-7.3 | 1.9-3.6 |
| Gemma 4 26B, a sixth | 8.3-11.0 / 5.7-8.4 | 5.1-6.8 |
| gpt-oss 20B, a half | 11.5-13.7 / 7.0-9.3 | 1.8-2.6 |
| gpt-oss 20B, a sixth | 11.9-14.2 / 7.5-9.7 | 4.9-5.7 |

  Built for all models of the common transformer whose experts the card knows (gpt-oss, Gemma 4 26B, Qwen3, Granite), but not timed with a real one on a real card [H]. All tokens go through a layer, 64 at a time: attention, what lies beside the experts and the choice; then what they chose comes, and the experts compute. Between two layers x is in the PC, so nothing waits on the card; its room for vectors grows by about 20 MB with gpt-oss 20B [C]. From 256 tokens on the clock decides between this and the processor, for shorter texts what it has said last. Tiny models: the bits of the scalar kernels [M]. If all experts have a place, 64 tokens run at once instead of 16.

  Layers that come for their turn (Gemma 4 31B) are read layer by layer already, 64 tokens at a time; there only the 16 inputs in a reading count: about 1,470 GB of weights for 2,048 tokens instead of 2,940. GLM-5.3 has no layers on the card at all.
  What lies where after the text. In a long text nearly every expert is used once, and counted like that the ones that are used often could no longer be told from the rest: the answer read more than after slices, and what the card dropped was called back in vain. Now the uses before the text decide while it is read, and its own count, slice by slice, afterwards. Experts read from the SSD, real choices through the real store without computing, another text and an answer before, 894 places on the card, 3,265 in RAM [R]:

| 1,000 tokens: agent / English / code | the text | the first 20 tokens of the answer | the next 40 |
|---|---|---|---|
| slices of 16 | 36,214 / 27,340 / 25,880 | 1,092 / 721 / 596 | 1,399 / 1,290 / 961 |
| layer by layer, each expert counted once | 7,479 / 6,777 / 6,988 | 1,890 / 1,455 / 1,148 | 1,833 / 1,849 / 1,192 |
| the same without calling back | 6,240 / 5,878 / 6,072 | 2,265 / 1,870 / 1,572 | 2,076 / 2,503 / 1,604 |
| the last 16 slices counted at once, layer by layer | 8,734 / 8,399 / 8,482 | 1,016 / 667 / 611 | 1,140 / 1,148 / 879 |
| built: all slices, after the text | 5,962 / 5,496 / 5,863 | 1,661 / 1,297 / 1,247 | 1,304 / 1,345 / 943 |

- An expert that lies in RAM and is rarely needed is not worth computing on the processor instead of sending it. AVX2, 4 threads: 0.07 ms each (1.32 MB, one input, 19 GB/s) [M] against 0.11 ms over PCIe [C]; but it is missing again the next time. Replay of the two texts, those less useful than what they would push off the card (or than 0.7 to 4 times that) computed, 0.05 ms for each layer with one [R, C]: 2,670 places 37.7 -> 37.8-38.6 ms a pass, 4,400 places 26.0 -> 26.6-27.3, 1,622 places 56.0 -> 52.8-54.0. The kernel with the card's bits would be slower than the one measured. Again for 8 bits and with the way back to RAM (3.34 MB, 50 GB/s for a processor against 12 over the bus, SSD of 2.6 GB/s beside it, 1,050 + 1,100 places, four recorded answers) [R, C]: every expert in RAM computed there, story +8%, talk +5%, Python and C++ +1%: the bus works while the SSD reads anyway.
- **What the card drops goes back to RAM** instead of being read again, if it has no copy there and is worth more than the least valued expert there. Hardly anything with 2 bits, much with 8, where card and RAM together hold less than half of the experts. Replay of four longer answers, 1,050 places on the card and 1,100 in RAM, from the SSD a token [R]: story 48.8 -> 26.2, talk 64.6 -> 32.7, Python 87.5 -> 50.8, C++ 84.7 -> 47.4, 60 to 93 brought back; 13.4 -> 19.3, 10.7 -> 16.4, 8.1 -> 11.6, 8.4 -> 12.2 tok/s with an SSD of 2.6 GB/s and 12 GB/s each way [C]. The program itself with drawn passes, 40 layers of 128 small experts, 4.4 rows, the same places, no limit [M]: 97-113 -> 39-55 from the SSD, 102-123 brought back. It only pays while the SSD reads something else: waited for, 0 to 17% are left. So it happens in the first list of a stop, never at one that reads nothing, and at most as many go back as the bus manages meanwhile, by the times just measured, unless a read costs so much more than the way back that even waiting pays (0.4 of them are needed again). Straight into the cache where the card can write there, else over the room for the way there; the first 8 are compared with the file.
  - The main model in 2 bits on the software card, 1,056 places and 1,095 in RAM, 53 tokens read and 60 written, without the limit, a pass while writing (23 passes, 2.57 tokens each) [M]: from the SSD 271.6 -> 166.4, from RAM 56.4 -> 161.6, 279.1 brought back, waiting for the SSD 198 -> 56 ms, same ids. No real card was measured.
  - It makes more lists: 142.4 instead of 118.9 a pass for the same 40.7 stops. Left so, as they run while the SSD reads. Calculated for each stop of two drawn series (39 and 38 stops with reads a pass; 23 ms a pass for computing; one brought back saves 0.4 of what a read costs more than the bus) with 0.1 / 0.2 / 0.5 ms a list [C]: a list of its own pays from one expert on up to 1.4 ms a list with 8 bits, 0.5 with 2 bits (12 GB/s, SSD of 2.6). No way back unless two or more go up: 2 to 4% slower, 19 to 29% where the bus is slow for the SSD. The cost of a list within the limit: -1.6 to +0.8%. The best choice at every stop, known beforehand, riding in the next list included: 0 to 0.2% faster with 12 GB/s and 2.6 or 24 and 5, 1.1 to 3.9% with 12 and 5 or 6 and 2.6.

### The attention memory on the card holds experts until a conversation needs it (31 December)

789 MB for 1,048,576 tokens: 415 for the index, 373 for 8,208 blocks in each of 11 layers. All layers lie in one room now, so that what a conversation uses begins at two places and grows from there: the table of angles once (8 MB less than before) and the raw keys, then the index, 1,024 blocks of every layer after the other, then the room for blocks, 16 of every layer after the other. Index comes into use by 4,096 tokens (1.6 MB), blocks by 64 (2.9 MB), before the pass that needs them; at most two places with 8 bits close at a time. Another conversation that is shorter gives them back. If the card does not give so much at once, every layer has a room of its own as before, and nothing is lent.

If experts have several sizes, as in the 2-bit file (24 layers with 1.25 MB, 16 with 1.36, the look-ahead layer with 1.77), the two largest pools get a part each, on both sides of the border between them, so that a pool still lies in one piece.

The 352 MB for pictures hold experts, too, behind that room and in the same way: `Gpu::Aside`, in which the encoder works, lies there for as long as a picture takes (`Gpu::lends`), and takes as many places as it needs. The experts that lay there have to come again afterwards, at most 107 of 8.5 bits, 0.14 s from an SSD with 2.6 GB/s [C].

A long text needs room, too, for the streams that wait between two layers: 128 MB for 2,048 tokens, 78 for the 1,248 that a card of 6.4 GB takes at once. Never is one read while a picture is looked at, so they lie in the same room (without pictures there is one just for them), and what they had of their own is 23 more places with 8.5 bits and 33 with 6.0 at any length [C]. While a text is read there are as many as before; afterwards up to so many experts have to come again. If nothing can be lent, they have room of their own as before.

Places on a card of 6.4 GB, the rooms for pictures and for long texts holding experts, too [C from the sizes in section 13 and the formulas of the program; 78 MB for the streams of a long text, a thirty-second of what experts have, counted in "before"]:

| tokens | 8.5 bits, 3.34 MB: 1.3.17 / 1.3.18 / 1.3.19 | 6.0 bits, 2.36 MB |
|---|---|---|
| 3,000 | 720 / 1,056 / 1,079 | 1,019 / 1,495 / 1,528 |
| 32,000 | 720 / 954 / 977 | 1,019 / 1,352 / 1,385 |
| 200,000 | 720 / 931 / 954 | 1,019 / 1,319 / 1,352 |
| 1,048,576 | 720 / 832 / 855 | 1,019 / 1,178 / 1,211 |

An earlier form of this table took 3.81 MB for an expert of 8.5 bits, having left out that 352 of the 2,854 MB in section 13 stay free for pictures; its numbers were at most 29 places off.

A tiny model on the software card, 79 places before and 97 now besides those lent, 300 tokens [M]: 13.8 -> 4.7 experts a pass come from RAM, 4.9 -> 3.1 stops, the same logits. The new order costs the programs nothing that could be measured there (24.3 and 26.9 ms a pass, before 26.9 and 26.5). How many fewer the SSD has to read with the main model is only calculated so far.

Checked with a tiny model of 128 experts a layer on the software card, bit for bit against the processor: one conversation that goes from a tenth of its room to nearly all of it by one text, layer by layer; the short conversations after it, which have all places again; and a card that breaks at the first thing it is asked after places have closed, whereupon the processor goes on from what was saved. This found an older fault: a pass that fails before it has fetched its rows of the n-gram table left reads under way, which wrote into memory that was gone if the model was closed then. It waits for them now.

## 11. How many bits the experts of the main model need (29 December)

One pass over 8,192 tokens the publisher has not tuned with (32 documents of 256: Japanese, code, English, talk), layer by layer, the experts of the publisher's files fetched for their turn, all fixed weights always those of the 8-bit file, the n-gram table in 4 bits for all. Against the 8-bit experts at 7,648 places [M]; tok/s calculated for an RTX 5060 Laptop, `--ram 5`, SSD of 2.6 GB/s, text / code, without and with `--spare on` and 19 GB free [C]:

| experts, bits as stored | MB each | KL | same best word | loss | next word right | tok/s | with `--spare on` |
|---|---|---|---|---|---|---|---|
| 8.5, on AVX2 instead of AVX-512: the floor | 3.34 | .018 +- .002 | 94.5% | +.004 +- .002 | 4,800 | 19 / 10 | 31 / 20 |
| 6.6 | 2.58 | .020 +- .003 | 94.1% | -.001 +- .003 | 4,828 | 30 / 16 | 44 / 31 |
| 6.0 | 2.36 | .023 +- .003 | 94.1% | -.005 +- .003 | 4,818 | 35 / 19 | 49 / 35 |
| 5.3 | 2.09 | .029 +- .003 | 92.9% | +.006 +- .004 | 4,804 | 43 / 24 | 55 / 42 |
| 4.3 | 1.70 | .042 +- .005 | 91.4% | +.006 +- .005 | 4,782 | 57 / 36 | 66 / 56 |
| 4.0 | 1.56 | .054 +- .005 | 90.4% | +.014 +- .006 | 4,812 | 63 / 43 | 71 / 62 |
| 3.2, those of the small version | 1.25 | .094 +- .010 | 87.6% | +.027 +- .008 | 4,772 | 77 / 65 | 81 / 80 |
| 2.4 | .94 | .182 +- .018 | 83.6% | +.065 +- .008 | 4,721 | 93 / 98 | 95 / 103 |

- The 8-bit experts themselves had 4,825 right. The small version is measurably worse than they are; an earlier test with 3,556 against 3,559 was too coarse to see it.
- **Many bits for experts that are used often, few for the others: does not work.** Within one text 30% of the experts take 83% of the uses, but which ones depends on the subject: those chosen on other texts take 41%. 6.6 bits for these and 3.2 for the rest: KL .062, loss +.014 +- .005 at 4.3 bits on average, worse than 4.3 bits for all [M].
- **Our own layout with feedback:** error of the output on new words, 64 experts of layer 20 [M]: R4 (4.1 bits) .0124, the publisher's 4.3 bits .0116, 5.3 bits .0059; R3-R3-R4 (3.4) .0285, the publisher's 4.0 .0278. So 6 to 14% fewer bytes for the same error, for 9 seconds of a core an expert: not built.
- **The publisher's file with 6.0 bits as it is** (`UD-Q5_K_XL`: all 40 layers and the head in 8 bits, token embedding in 6, its own n-gram table in 5 (Q5_1)) against the 8-bit file with its own table in 8 bits, the same places [M]: KL .024 +- .003, same best word 93.9%, loss -.003 +- .003, next word right 4,795 against 4,816. Within what the 8-bit file differs from itself on other kernels, so it is on the shelf.
- Real speed without a card, 4 cores, `--ram 5`, an SSD that gave 4.2 GB/s, no guesses, text / code [M]: 8 bits 6.8 / 5.2 tok/s (a sixth of its experts lay in RAM, for want of disk), 6.0 bits 7.1-7.4 / 6.5-7.3. Of 135 ms a token, 49 wait for the SSD; what the fixed weights cost stays the same.
- **The cache of the system is for experts that are asked for again and again.** With `--spare on` all of them went through it at first; that was slower than without: 5.9-6.2 / 4.8-5.3 tok/s against 6.9-7.3 / 6.6-7.1. Reads through it come more slowly, and the rare ones drove out the others. Now only an expert whose uses within the last 128 tokens or so add up to more than 1.5 goes through it; the rest is read past it. 6.0 bits, about 8 GB free, text / code [M, single runs that scatter by 5 to 10%]: 400 tokens from an empty cache 8.6 / 5.84 against 6.9 / 5.79; the first 120 from an empty one 7.0 / 5.9 against 7.7 / 6.1; 120 with a full one 9.9 / 7.0 against 6.9 / 6.7. Limits of 0.6 and 2.5 were no better.
- **6.0 against 8 bits, written answers** [M]: 20 short problems with one right number, temperature 0: 19 against 18 right. The six orders, seed 1, one reader who did not know which was which (`tests/six/blind/qwen4-6-8.md`; A is the one with 8 bits in 1, 2, 4 and 6, with 6 bits in 3 and 5): 8 bits better in three (1; 2 and 5 by a little), 6 bits in one (3, where the other had a fact the wrong way round), two equal. That leans towards 8 bits, but one text each with one seed cannot tell it from chance; the 7,648 places above show no loss. The 8-bit side wrote with the 4-bit n-gram table for want of disk, the other with its own.
- **Bits by the router's weight of this use: quality holds, too slow.** The uses with the smallest weights, whose squares make at most s of the sum of the 8, get few bits, the others all. Fixed weights and n-gram table (Q5_1) from the file with 6.0 bits for all, 30 of the 32 documents, 7,170 places, against the 8-bit experts, which have 4,556 next words right [M]. tok/s as in the table above, text / code [C], at the very best: base and refinement together as large as the whole, not one request more, which uses are small drawn by layer from the measured share. The publisher's own files with 4.3, 3.2 and 2.4 bits stand in for the base.

| full + few bits, s | uses with few bits | KL | loss | next word right | card | card, `--spare on` | no card |
|---|---|---|---|---|---|---|---|
| 6.0 for all | 0 | .0237 +- .0027 | +.002 +- .003 | 4,530 | 35 / 18 | 48 / 35 | 8.9 / 6.5 |
| 8.5 + 4.3, 5% | 8% | .0186 | +.003 | 4,548 | 20 / 10 | 32 / 21 | 6.1 / 4.3 |
| 8.5 + 4.3, 10% | 21% | .0197 | +.005 | 4,543 | 22 / 11 | 35 / 22 | 6.7 / 4.7 |
| 8.5 + 4.3, 20% | 38% | .0223 | +.003 | 4,530 | 25 / 13 | 39 / 25 | 7.5 / 5.3 |
| 6.0 + 4.3, 5% | 8% | .0236 | +.003 | 4,533 | 35 / 19 | 49 / 35 | 9.1 / 6.6 |
| 6.0 + 4.3, 10% | 21% | .0239 | +.000 | 4,553 | 37 / 20 | 50 / 37 | 9.5 / 6.9 |
| 6.0 + 4.3, 20% | 38% | .0251 | +.004 | 4,533 | 39 / 21 | 53 / 39 | 9.9 / 7.3 |
| 6.0 + 4.3, 40% | 62% | .0276 | -.001 | 4,544 | 43 / 24 | 56 / 43 | 10.7 / 7.9 |
| 6.0 + 3.2, 20% | 38% | .0331 | +.002 | 4,540 | 43 / 24 | 56 / 43 | 10.7 / 7.9 |
| 6.0 + 2.4, 20% | 38% | .0479 | +.004 | 4,531 | 46 / 26 | 58 / 45 | 11.3 / 8.4 |

  The errors of the losses are +-.003 to .005. What reaches the speed of 5.3 bits for all (42 / 23 here) also has its KL (.029), and that is one plain file.
- **Bits by the direction of the input: stopped at the first number.** E[x x^T] of the 2,048 inputs that gate and up of all experts of a layer share, from the engine with 6.0-bit experts: 49,152 tokens (192 pieces of 256, web pages, code, talk) to choose by, the 8,192 test tokens to judge on, floor .001 of the mean [M]. Bits a weight saved in gate and up at the same error, half log2 of arithmetic over geometric mean [C]; in brackets with whole widths of 2 to 8 in at most three groups, at 4 bits:

| layer | strongest direction / 256 of 2,048 hold | by columns | feedback alone, one width | by columns beside feedback | rotation shared by the layer | the same judged on its own texts |
|---|---|---|---|---|---|---|
| 2 | 30% / 63% | .11 (.04) | .47 | .02 (.00) | .48 (.41) | .59 |
| 10 | 24% / 55% | .07 (.03) | .31 | .02 (.00) | .31 (.23) | .43 |
| 20 | 14% / 51% | .04 (.00) | .17 | .02 (-.01) | .17 (.08) | .36 |
| 30 | 17% / 53% | .06 (.02) | .21 | .01 (-.02) | .21 (.11) | .38 |
| 38 | 29% / 64% | .16 (.07) | .40 | .02 (-.01) | .40 (.33) | .58 |

  Few directions are strong, but the other 1,800 share the rest too evenly. Feedback and a rotation reach the same bound, and feedback alone is already there. The last column is too good by the noise of the sample, and even that stays below 1.0. Not looked at: down, whose inputs are the expert's own, and inputs expert by expert.
- **Fixed weights in 6 bits: too much error where the bytes are.** 7,648 places against the 8-bit file, experts in 6.0 bits if not said otherwise, n-gram table in Q5_1, rounded to Q6_K from the 8-bit values by a plain search without the publisher's weighting [M]. "More" is the KL over that of the first row, compared place by place.

| in 6 bits | MB in 8 bits | KL | more | loss | next word right (8 bits: 4,823) |
|---|---|---|---|---|---|
| nothing | | .0228 | | +.002 +- .003 | 4,795 |
| everything but routers | 2,330 | .0308 | .0080 +- .0011 | +.001 | 4,811 |
| the same, experts in 8 bits | 2,330 | .0286 | .0058 +- .0012 | +.002 | 4,809 |
| head | 540 | .0233 | .0005 +- .0001 | +.003 | 4,801 |
| shared experts | 134 | .0234 | .0006 +- .0008 | +.001 | 4,811 |
| linear layers | 1,280 | .0262 | .0034 +- .0008 | +.000 | 4,825 |
| mixing | 372 | .0284 | .0056 +- .0012 | +.004 | 4,808 |
| head and shared experts | 674 | .0239 | .0011 +- .0008 | +.002 | 4,811 |
| these and the inputs of the linear layers | 1,680 | .0256 | .0028 +- .0008 | +.004 | 4,812 |
| these and the outputs of the linear layers | 950 | .0266 | .0038 +- .0006 | +.009 +- .002 | 4,806 |

  Speed without a card, 4 cores, `--ram 5`, 120 tokens, no guesses, middle of three runs that scatter by 5 to 15%, text / code [M]: AVX-512 everything 6.8 / 6.1 -> 8.0 / 6.9, head and shared experts 7.4 / 6.1 -> 8.0 / 6.8; AVX2 6.9 / 6.0 -> 8.0 / 7.7 and 7.7 / 6.6 -> 7.9 / 6.8. Head and shared experts save 154 MB, 65 places.
- **Where the error of the experts comes from:** 4.3 bits instead of 6.0 for five layers at a time, more KL [M]: layers 0-4 .0029, 5-9 .0015, 10-14 .0009, 15-19 .0022, 20-24 .0020, 25-29 .0017, 30-34 .0019, 35-39 .0028 (each +-.0004 to .0012); together .0161, all layers at once .0159: it adds up and lies everywhere. By part, in all layers: gate .0042, up .0048, down .0074. Up to the gate .0022 are left: layers 5-14 alone use that up, for 7% fewer bytes.
- **Bits by the token: the context carries the error on.** Every 16th place computed with 6.0-bit experts, the 15 between them, and so nearly all that is in the attention memories and the linear attention, with fewer; four runs, 1,888 places, against the 8-bit file, fixed weights in 8 bits for all [M]:

| bits of the others | KL of the places in 6.0 bits | loss | the same places if they are in few bits too |
|---|---|---|---|
| 6.0 | .0228 +- .0032 | +.011 +- .007 | |
| 3.2 | .0532 +- .0061 | -.006 +- .012 | .0950 |
| 2.4 | .0969 +- .0115 | +.014 +- .010 | .1748 |

  More than 40% of what the few bits add comes through the context. Stopped there; the real mix, in which unsure tokens leave states of 6.0 bits, was not run and would lie lower. Of the sure tokens themselves (probability .97 or more in 3.2 bits) KL is .022 and .3% have another best word (.002 and .07% in 6.0). Unsure at .97: Japanese 81%, English 89%, chat 67%, code 23% of the places; these are texts of others, in its own answers a model is surer. So plain text would hardly get faster anyway.

## 12. The constants of the engine with experts of 2.4 MB, without a card (31 December)

The file with 6.0-bit experts, `--ram 5`, 843 places, 4 cores, temperature 0, four answers of 400 tokens. Real runs, tok/s with guesses / without (copied words stay on) [M, one run each, AVX2 the second of two]; the ids are the same:

| | story | talk | Python | C++ |
|---|---|---|---|---|
| AVX2 | 8.6 / 8.7 | 8.3 / 7.9 | 8.3 / 6.9 | 8.6 / 6.5 |
| AVX-512 | 9.4 / 9.0 | 8.2 / 8.1 | 8.5 / 7.2 | 8.9 / 7.3 |
| kept a pass, right (AVX2) | 1.39, 52% | 1.39, 65% | 2.98, 87% | 3.06, 92% |
| ms a token: fixed weights / experts / waiting for the SSD / guessing | 39 / 19 / 53 / 6 | 38 / 18 / 58 / 6 | 27 / 14 / 72 / 7 | 24 / 13 / 73 / 6 |
| MB a token from the SSD, with / without | 200 / 168 | 215 / 199 | 259 / 260 | 255 / 269 |

A further token costs a pass 52 to 88 ms where a pass of one takes 113 to 148 [M]; the program's own estimate says 56 to 85. So it knows what guesses cost.

Replay of the recorded passes [R], for (a) with six guesses recorded at every place, wrong ones too. The SSD gives 2.4 GB/s in it (single experts at random places: 1.7 to 2.1 [M]); it comes out 3 to 12% below the real speeds, waiting and bytes within 11%. Change against today, story / talk / Python / C++:

| | |
|---|---|
| a guess must be worth .7 / .85 / 1.2 / 1.4 times its cost | -8 -4 -7 -5% / -3 -1 -5 -2% / -1 +1 0 -9% / 0 +3 -4 -9% |
| no guesses | 0 +3 -5 -10% |
| at most 2 / 3 / 4 | -2 -6 0 -4% / -2 0 +1 -2% / -1 0 -1 +1% |
| *it knows which guesses are right* | *+11 +18 +15 +9%* |
| reading ahead from a lead of 1.05 / 1.15 / 1.6 / 2 / none instead of 1.3 | -5 -6 -12 -11% / 0 +1 0 0% / -3 -4 -5 -6% / -6 -6 -8 -8% / -8 -8 -12 -11% |
| *it knows the experts of the layer, or of the next one too, when it reads ahead* | *+15 +14 +10 +11%, +25 +23 +13 +14%* |
| the last 128 tokens count .1 / .15 / .6 instead of .3 | +1 +3 +1 0% / +1 +2 +1 0% / -1 -2 -1 -1% |
| ages 4 and 128 / 8 and 64 / 8 and 256 / 16 and 128 instead of 8 and 128 | 0 0 0 0% / 0 +2 +1 0% / -1 -2 -1 -1% / -1 -1 0 0% |
| 1,000 / 1,200 places | +8% / +17% in all |

- Reads in pieces of 256 KB to 1.2 MB instead of whole, 8 or 32 at once: 1, 2, 4 or 8 experts arrive no sooner, mostly 2 to 20% later [M].
- Kernels, experts from RAM, one input, four cores: K5 52 (AVX2) and 58 GB/s (AVX-512), K6 56 and 58, B8 56 and 61, where only reading the RAM gives 70 to 75 [M]. A perfect kernel would save about 4 ms of 117 a token [C].
- So only more places, or better knowledge of what comes next, would help; no constant does.

## 13. Where the memory goes, 1,048,576 tokens of room (31 December)

The file with 6.0-bit experts, `--ram 5`; every block above 64 KB was logged where it is taken, with the pages that are really there, against what the system counts [M]. The card was the software one with 6.4 GB; what a real driver takes in RAM is not known from here. The file with 8-bit experts has the same fixed weights, so only the number of places differs [C].

RAM, MB:

| | without a card | with a card | needed |
|---|---|---|---|
| fixed weights | 2,574 | 8 | every pass |
| places of their own for experts | 1,540 | 3,780 | |
| index of the attention memory, scales, 100 MB of blocks | 566 | 566 | as the conversation grows; **holds experts until then** |
| tables by block that do not | 43 | 55 | the same, but taken at once |
| linear attention | 107 | 107 | every pass; with a card only when the conversation leaves it |
| room for vectors on the card, there and back | - | 97 (booked 117) | mostly a copy of what only the card uses |
| way of the experts | - | 67, booked twice | the second only if the SSD cannot be read into the driver's memory |
| driver | - | 74 booked | ? |
| pictures, if the file for them is there | 32 booked | 112 booked | only with a picture |
| the program besides | 80 to 110 of 160 booked | the same | |

Without a card the whole program with its server, two conversations and 25,000 tokens read came to 4,943 MB at most, 4,925 at the end [M]. So only about 75 MB can still be had there, 31 places of 2.4 MB, 1 to 2% [C].

The card, MB of 6,400: fixed weights 2,566, experts 2,854 at best, linear attention 122, room for vectors 49, small things 12, and 797 of attention memory, none of which holds experts: 415 for the index of 1,048,576 tokens, 373 for 8,204 blocks in each of 11 layers, as many as 16 tokens can look at in the worst case, 9 for the same table of angles 11 times. A conversation of 3,000 tokens uses about 45 of them, one of 32,000 nearly all of the blocks. 352 more stay free for pictures.

Replay with 8-bit experts, card and RAM as two shelves with the way back, SSD 2.6 and bus 12 GB/s, side by side [R, C]; added one after the other, a conversation of 3,000 tokens, places on the card + in RAM:

| | places | story / talk / Python / C++ |
|---|---|---|
| today, with the file for pictures | 749 + 1,255 | |
| the card's attention memory holds experts until it is needed | 957 + 1,255 | +12 +11 +10 +9% |
| and the room for pictures | 1,062 + 1,255 | +18 +16 +16 +14% |
| and RAM: small copies of the card's room, the second way only where it is used | 1,062 + 1,303 | +19 +17 +17 +16% |
| and the linear attention while it is on the card | 1,062 + 1,335 | +20 +17 +19 +18% |
| and the room for pictures in RAM | 1,062 + 1,368 | +20 +17 +20 +19% |
| and the tables by block | 1,062 + 1,383 | +21 +18 +20 +20% |
| all of it without a file for pictures, against 854 + 1,288 | 1,062 + 1,383 | +13 +11 +13 +13% |
| all of it at 32,000 tokens, against 749 + 1,150 | 854 + 1,278 | +8 +8 +10 +10% |

**Built, the RAM side:** the linear attention while the card has the conversation (107 MB), and the room for pictures until one is looked at (32 MB, 112 with a card), hold experts. The whole program with the 6.0-bit file at `--ram 5`, two conversations, pictures of 2 megapixels before and in the middle, a text of more than 2,048 tokens, the same answers as before [M]: without a card at most 4,937 MB as the system counts it (4,908 before); with the software card, own memory without what that one gives to buffers, 4,887 (4,790 before).

**Not built: smaller copies of the card's work room on the PC.** Since long texts are read on the card the room is 63.3 MB with 1,048,576 tokens, twice 63.3 on the PC, of which 109 MB are booked [M]. What only the card uses are 21 MB for the attention; the rest has to be there twice, as reading brings results back up to byte 52 million of it. Putting the attention last would save 33 MB, 17 of which are not booked today: 4 places of 3.34 MB [C]. The second way of the experts, 67 MB that are booked and not taken where the SSD can be read into the driver's memory, would be 20 places, about +0.6% [C]; but it is the largest part of what is left if a driver takes more than expected.

What is left for the driver at `--ram 5`: 1,323 MB are booked besides the experts, 1,132 of them used by the program itself, so 191 MB, or 124 with the second way [C from the blocks measured above]. The room for vectors is booked with 42 MB and the attention now, 21 MB more than before for both copies.

**The limit is looked at after every answer** (`Model::keep_limit()`). What more than 1% is over comes from the experts' places, down to 1% under it. With a block of 300 MB that nobody booked, `--ram 5` without a card: 5.20 GB after the first answer, 4.95 after the look, 4.99 seven answers later, the same text; without a block nothing happens in 20 answers, 4.93 GB [M, Linux]. It comes too late for the first answer itself, which reached 5.23 GB: much of the RAM is only taken when a conversation begins. A driver's memory that the system does not count for the program is not seen either.

## 14. An agent without a card: fewer useless tokens (31 December)

65 to 85 % of the time of a long order is writing, 15 to 35 % reading, so what counts is what is written for nothing. The same two orders in a row, a long one for seven files and one to go on, with the 2-bit main model, 4 cores and no card [M]:

| | long order | go on | together |
|---|---|---|---|
| before, 4 runs | 475 / 599 / 1,356 / 622 s | 700 / 971 / 1,298 / 1,124 s | 1,786 s on average |
| calls are judged while they are written, 3 runs | 516 / 717 / 634 s | 568 / 392 / 590 s | 1,139 s on average |
| a fault that is written once more is told at once, shorter results, 1 run | 574 s | 499 s | 1,073 s, within the spread of the three |

- Fitted to 52 calls of these runs: a call costs 6.3 s before a letter of its own is written or read (about 57 tokens around it are written, 77 of its result are read), 1,000 letters of text 28 s, of the old lines of a change 31, of the new ones 17, of a result that is read 3.4, and 36 more for 1,000 letters that are Japanese. The spread is 6 s a call.
- **Closed: the layout of a call in one pass.** 13 to 20 tokens of a call can go on only one way. The look-ahead layer guesses nearly all of them along with the rest; only 1.5 passes a call begin at one, 0.82 s, of which 0.3 s could be saved, as the tokens would have to be computed in the pass before [12 calls of the real model M, the saving C]. Writing the command itself is most of a short call, and reading a result of a few words takes 0.8 to 2.8 s: a call that is not made is worth more than its layout.
- Of 28 commands in eight orders, 16 were for nothing (chmod, sh -n on files that were checked already, ls): 7 s each, 2 to 3 % of the time.
- What is broken off after the first lines: a document nobody asked for, a file written once more as it is, a change whose old text is not in the file or copies more than 24 lines.
- The search service was out of its quota in the second of the three runs and for part of the third; builds ran beside the second.
- A run between them is not in the table, as its long order did not reach its goal: fourteen changes put the same eight lines in and took them out, no call was left, and six of seven files were missing. Since then the second such change is refused, the missing files are named, and edit_file cannot be the next call. The third run is with that; nothing went to and fro in it, so on the real model the refusal itself has not been seen at work, only in the tests.

## 15. The card programs under the validation layers (31 December)

No real card was there: llvmpipe and SwiftShader with the Khronos layers 1.3.275, core, synchronization and (llvmpipe) GPU-assisted validation. The programs for the card and whole tiny models ran with core and synchronization, the programs alone also GPU-assisted (no access outside a buffer; the one for products was not through after 250 s). The layers do not report a barrier that is missing between two compute steps (tried with one taken out), so an own aid ran the steps between two barriers backwards or shuffled, and each step in pieces from the last to the first [M].

- Mended: with pictures a table was read in the step that wrote it; a list read what the list before had written with only a fence between them; the delta programs read a stage number as a float, so small that a card may take it for 0. The bits are the same as before.
- Now asked for: the largest single piece of memory (an RTX 4070 SUPER on Windows says 2 MB less than 4 GB), and whether RAM can be taken over for a buffer.
- Left as harmless: "write after read" at the first copy of experts in a list. The step beside it reads other parts of the same buffers; the layer looks at whole buffers.
- Left as SwiftShader's own: it does not say that it can take over RAM, but does, as our test at the start proves.

## 16. Where a written token goes on an 8 GB laptop card, 6.0-bit experts (31 December)

**Calculated, no card was measured, and no replay was made for these numbers of places.** Text, ms a token, `--ram 5`, 6.4 GB of the card, 1,690 experts in RAM. Assumed: 384 GB/s of memory on the card, of which half is reached; bus 25 GB/s; SSD 5 to 7 GB/s; 0.1 ms a list; 2.9 tokens kept of 4.1 a pass; nothing at the same time. All [C]:

| | 3,000 tokens, 1,528 places | 32,000, 1,385 | 1.3.17, 1,019 + 1,597 |
|---|---|---|---|
| the card computes: 4.2 GB of weights a pass (22.4 if it reaches a sixth) | 7.5 | 7.5 | 7.5 |
| experts from RAM over the bus | 5.6 | 6.2 | 7.8 |
| experts from the SSD, 13 to 15 a token (1.3.17: 21) | 4.5-6.3 | 5.0-7.0 | 7.0-9.8 |
| 38 to 40 stops a pass, 1.4 lists each, and 3 ms of barriers and steps | 2.8 | 2.9 | 3.0 |
| processor: guesses, choice, rows | 0.9 | 0.9 | 0.9 |
| sum | 21-23, 43-47 tok/s | 22-24, 41-45 | 26-29, 35-38 |
| the same if the card reaches a sixth | 26-28 tok/s | 25-27 | 23-24 |

It rests on: experts to the card and stops, the replay of section 10 for 1,622 and 2,400 places with 3,200 in RAM, carried on to these places [R]; from the SSD, the replay of the way back at 1,050 + 1,100 places [R], carried on so that it gives the gains of section 13; code reads about twice as much as text. The longer look into the attention memory at 32,000 tokens is not in it. 100 places more (236 MB) are 3 to 4%.

What is left without changing the output [C]:

- Guessed experts that lie in RAM go over the copy queue while the card computes: closed in section 10 with 2 bits, as the lists it needs (4 ms a pass) cost all it brings. With 6.0 bits the bus takes 16 ms a pass instead of 5.5, of which the replay hid 58%: 9 ms less, 4 for the lists, 1 for what wrong guesses push out. +6 to 7%, 4% on a slow card. A replay with these places decides.
- How far to guess: the line through the timed passes makes a further token look cheaper than the experts it brings. Section 10: code +2 to +13%, stories and talk -1 to +2%, with 2 bits. Dearer experts should make it more, which was not replayed.
- Nothing else above 3% was found. Still closed: rare experts computed by the processor (it paid with a bus of 12 GB/s, here it has 25); the output head on the processor (540 MB are 229 places, about 8%, but reading them there takes 11 of about 65 ms a pass).
