# Rewriting a text in long passes: the plan

26 December 2026. [C] calculated, [R] replayed from recordings, [M] measured; nothing of it is built. PC of the figures: DDR5-5600, 8 cores, 5 GB of RAM for the engine. The output stays exactly the same.

## The way back
The next pass must start from an EXACT state, because its words count. Inputs in half precision give only a draft state.

**Cheaper: keep what goes INTO the layers, not what comes out.** A linear layer reads its input as 8-bit numbers with a scale (`places` / `fill` in qwen4.cpp). From these bytes one product (`qkvz`, `ba`), the convolution and the rule give key, delta, decay and state again, bit for bit. No experts, no attention, no output product, no SSD.

| kept during a long pass | MB |
|---|---|
| state at the start of the pass (30 x 2.1), its open group of 16, three rows of convolution | 63 + 12 + 3 |
| 8-bit inputs of 30 linear layers, 256 rows x 2.3 KB | 18 |
| inputs of the n-gram convolution (one layer) and last residual rows for the look-ahead layer, 256 rows each | 8 + 8 |
| attention memory: nothing, its tail is cut off; for step 3 the 8-bit keys and values of the rows | 0 / 4 |
| **together** | **112 / 116** |

- Time per row put back: .7 ms (AVX-512) / 1.2 (AVX2) [C: 759 M of the 3,300 M products of a row, plus the rule], against 6.3 / 7.9 ms for a row of a pass of 256. Nothing is measured.
- The 116 MB are 90 of 1,803 expert places: +5% reads in short passes [R, `slots.py`]. Included.
- After the first changed place the new words come from the exact state and are final. The next pass begins right behind them, not at a row 64, 128 or 192. That pays for most of the way back.
- **The other ways:** (a) states at 0 / 64 / 128 / 192 alone: 190 MB and 32 rows again per change: worse than both. (b) Only key and delta, in full precision: 190 MB more, 2 ms per 16 rows: 0 on real edits, up to +6 tok/s in the table below. Not worth it. (c) Repair inside the same pass: impossible, a wrong row shows only behind the last layer. (d) No saving at all, the rows up to the change computed again by the whole model: 78 MB and nearly no new code: this is step 1. (e) Later places repaired without any pass, by the change seen before, a word left out, or one word for one: right in 11% of 134 later places [R]. Dead.

**Corrected table** [C, `round3.py`; cold new words 33 ms, one word more per repair, 5% / 30% of the changes hide another one behind them]:

| changes | rows | AVX-512, SSD 7 | AVX2, SSD 7 | AVX-512, SSD 14 | AVX2, SSD 14 |
|---|---|---|---|---|---|
| every 50 words | 16 (now) | 44 | 43 | 78 | 75 |
| | first place only, length chosen | 42 | 41 | 75 | 72 |
| | all places, 256 | **70 / 62** | **57 / 50** | 92 / 81 | 63 / 55 |
| every 100 | 16 | 46 | 45 | 84 | 80 |
| | first place only, length chosen | 55 | 52 | 94 | 79 |
| | all places, 256 | **85 / 77** | **69 / 62** | 111 / 100 | 75 / 67 |
| every 200 | 16 | 48 | 47 | 88 | 85 |
| | first place only, length chosen | 84 | 69 | 127 | 92 |
| | all places, 256 | **103 / 99** | **83 / 79** | 136 / 130 | 90 / 86 |


- **AVX2 with an SSD of 14 GB/s: no gain below 200 words between changes**; passes of 64 are best there (94 / 93 at every 200). So the program must choose the length from its own measured pass times.

**Real edits** [R + C, `corpus.py`; 102 files before and after a commit of this repository, 87,500 words, at most 900 each; a stand-in, not requests of users]: **2.5 changes per 1,000 words, 6% new words** (middle of the files 3%), 9 words per change in the middle, 22 on average; one in three changes is longer than 15 words. tok/s over everything, length chosen while writing:

| | AVX-512, SSD 7 | AVX2, SSD 7 | AVX-512, SSD 14 | AVX2, SSD 14 | GLM, SSD 7 / 14 |
|---|---|---|---|---|---|
| 16 rows (now) | 48 | 47 | 86 | 83 | 4.3 / 8.5 |
| **1:** long pass, rows computed again | 73 | 64 | 114 | 87 | - |
| **2:** long pass, 8-bit inputs put back | **89** | **77** | **131** | **94** | 10 / 18 |
| **3:** later places repaired too, 5% / 30% | 98 / 96 | 82 / 80 | 137 / 135 | 96 / 96 | 11 / 20 |
| files at 100 or more after step 2 / 3 | 45 / 52% | 25 / 25% | 86 / 92% | 39 / 44% | 0 |

- GLM: way back charged with nothing; +-50% as everywhere.
- Load [C, `load.py`]: MB read per word about 99 -> 50 (step 2) -> 43 (step 3). Rows computed per word 1.06 -> 1.34 -> 1.23, but a row of a long pass costs 4.2 instead of 7 ms of all cores (AVX-512): less processor time as well.


## The steps
What the code does today (HEAD 666fa91): `kUndo` = 16 (model.h:38) limits everything. Plain transformers can already take back any number of tokens (transformer.cpp:391); only decode.cpp keeps them at 16.

**Step 0, measure (one existing cloud machine, under two hours).** `--batch 16 / 64 / 128 / 256` over a finished rewrite; ten rewrites that the MODEL writes on real requests (5 files, 3 letters, 2 configurations): changes per 1,000 words, share of new words. *Stop everything* if a row of 256 is not at least 1.8 times as cheap as a row of 16 (calculated 3.2 on AVX-512 with SSD 7, 1.5 on AVX2 with SSD 14), or if changes lie under 70 words apart in most rewrites.

**Step 1, long copying passes, rows computed again (all models).**
- `decode.cpp`: once 32 copied words in a row were right, one pass of 64, 128 or 256 rows; length from the measured time by length and the distance between changes so far. These passes stay out of the least squares of `per_guess()`. Never longer than `room() - 1`: dropping old blocks (`make_room`) cannot be undone.
- Head: 256 rows of scores are 256 MB. Compute it in tiles of the vocabulary and keep the 20 best of each row; `draw()` needs no more. The noise depends on the position only, so the drawn text stays the same.
- `qwen4.cpp`, `delta_net.cpp`: `mark()` copies the state at the start of the pass; `accept(n)` further back than 16 restores it and runs the first n rows again. Also in the mark: the n-gram convolution (qwen4.cpp:390) and the look-ahead row (qwen4_ahead.cpp:34).
- **Attention memory:** `accept_blocks()` already cuts off any number of tokens: slots freed, records and index scales cleared, and the ring of raw index keys holds 512 rows. Only `select()` counts on 16: which blocks were looked at is booked at once for rows more than 16 from the end (`firm`, block_memory.cpp:157), and that cannot be taken back. In long copying passes no row may be firm; the list then holds up to 1.4 million entries, so 4 bytes each instead of 16 (6 MB, only beyond 2,048 words of conversation).
- A stop, the end mark, or the reader closing the page inside a long pass is the same way back.
- *Test:* selftest, new line: 256 rows with a wrong word at 0, 1, 15, 16, 17, 63, 64, 255; accept; then 12 words, the scores compared bit for bit (difference 0, as "batch size does not matter" does today), also after save and load; `use`, `slots`, `evicted` equal. `sweep.py`: one more option, long passes on / off, crossed with instruction set, threads, budget, drawn / not drawn. `gate.py`: the `copy` prompt longer, both programs the same ids.
- *Brings:* 48 -> 73, 47 -> 64, 86 -> 114, 83 -> 87. *Stop* if the ten rewrites gain under 15% on the cloud machine: keep the tiled head, drop the rest.

**Step 2, 8-bit inputs put back instead of rows computed again.**
- Cut `linear()` in two: memory part (products `qkvz`, `ba`, convolution, norms, rule) and output part. The memory part takes ready inputs. Same cut in delta_net.cpp and glm5.cpp (lines 115-135). The bytes live in memory lent by the expert cache, as the buffers of long passes do.
- *Test:* the strongest one there is, since step 1 stays in as the reference: state, key, delta, decay, convolution bytewise equal on both ways, for every row 0-255, on the tiny models of all kinds.
- *Brings:* 73 -> 89, 64 -> 77, 114 -> 131, 87 -> 94. *Stop* if a row put back costs more than a third of a row of the pass (planned: a ninth to a sixth).

**Step 3, repair of the later places.** After the first place: put the old rows back behind the new words up to the next place (linear layers from the bytes, attention from the kept 8-bit keys and values, moved to their new positions), write the new words, and so on; then return to the exact state behind the first place. All of this is only a draft.
- *Test:* the same ids as step 2 for every setting; and a run in which every repair is spoiled on purpose must still give the same ids, only later.
- *Brings:* +8% on real edits, but 42 -> 70 at a change every 50 words. *Build only* if step 0 finds the changes mostly under 200 words apart AND at most 60% of the changes hide another one.

**Models without linear layers:** step 1 without mark and without computing again (cutting off keys and values is the whole way back), so they get step 2's gain at once; step 2 does not exist for them. Their gain comes from the SSD: where the whole model lies in RAM, 16 rows are already held by arithmetic, and long passes bring little [C]. **Order:** decode.cpp and the head with a plain transformer first (smallest change, whole path tested), then Qwen4's mark, then step 2, then GLM.

## Weak places
- .7 / 1.2 ms per row put back, and all times of long passes, are calculated. Step 0 checks the second, step 2 the first.
- Commits are not requests: a model also changes things nobody asked for, which would move changes closer together. Therefore step 0 counts on the model's own rewrites.
- A hidden change is modelled as one that appears in the next pass and spoils the repair behind it with the same chance. 
- The bytes of GLM's state are not counted. Packs whose matrices take floats would keep floats: 63 instead of 18 MB.

## A possible fourth step: scouts
Measured on 26 December [M, cloud machine, its SSD about 1.5 GB/s, 5 GB, reading in passes of 256]: AVX-512 18.2 ms per row, the SSD idle 28% of the time and the threads waiting for experts 37%; AVX2 25.2 ms per row, 48% and 20%. A pass reads 25.2 MB per row; 59% of the experts come from RAM.
If the first quarter of the rows runs one layer ahead, its routers name experts for certain while the SSD would stand idle. Upper bound with perfect overlap [C]: 18.2 -> 13.0 ms (AVX-512), 25.1 -> 20.1 ms (AVX2). A faster SSD leaves less to gain. In passes of 2,048 rows nobody waits (4% and under 1%), so this pays only where 256 rows are forced, as in rewriting. To be looked at after step 2.
