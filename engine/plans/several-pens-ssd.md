# Several streams in one pass: what the SSD does

27 December 2026. Four sets of 8 parts, 160 words each, temperature 0, written by the engine; the experts of every word recorded one by one [M], then replayed with S parts side by side, today's rule for the cache, no guesses, all prompts read first [R]. Ms and tok/s are calculated [C]: AVX-512 on the cloud machine, 53 ms + 10.6 per further word of a pass (measured for words of one text, not for streams), SSD at 75% of its nominal speed, .15 ms per layer, reading while the experts at hand are computed. The model gives 58-84 ms of waiting for 4 words at 200-250 MB; measured were 50-84.

**MB read per word**

| | with today's guesses, 5 GB [M] | 5 GB: S = 1 / 2 / 4 / 8 | 8 GB | 12 GB |
|---|---|---|---|---|
| 8 chapters of one text (Japanese) | 66 | 45 / 48 / 50 / 53 | 11 / 11 / 11 / 11 | 3 |
| profiles of 8 persons (Japanese) | 53 | 32 / 31 / 30 / 29 | 7 / 7 / 7 / 6 | 3 |
| 8 parts of one Python module | 139 | 113 / 118 / 123 / 121 | 39 / 40 / 42 / 42 | 8 / 8 / 8 / 7 |
| 8 unrelated replies | 96 | 106 / 122 / 148 / 174 | 40 / 46 / 58 / 74 | 11 / 11 / 12 / 15 |

**tok/s of all streams together, S = 1 / 2 / 4 / 8**

| | 5 GB, 3.4 GB/s | 5 GB, 7 GB/s | 5 GB, 14 GB/s | 8 GB, 3.4 GB/s |
|---|---|---|---|---|
| chapters | 15 / 22 / 28 / 31 | 17 / 27 / 38 / 46 | 18 / 30 / 45 / 58 | 18 / 30 / 44 / 59 |
| profiles | 16 / 25 / 35 / 44 | 18 / 29 / 43 / 57 | 19 / 31 / 46 / 62 | 18 / 30 / 46 / 62 |
| Python module | 11 / 14 / 15 / 17 | 14 / 20 / 25 / 28 | 17 / 26 / 35 / 42 | 16 / 23 / 31 / 37 |
| unrelated | 11 / 13 / 13 / 12 | 15 / 20 / 22 / 22 | 17 / 26 / 32 / 34 | 15 / 22 / 26 / 25 |

- Streams of one subject share their experts: the MB per word hardly grow with S. Unrelated ones do not.
- A stream that sits out while its experts are missing: useless. At 5 GB every stream misses at least one expert in every pass; even at 8 GB 91% or more do.
- Choosing the streams with the fewest missing experts, if one knew them: 0-17% fewer MB, at most 8% more tok/s at 5 GB.
- Two halves of the streams, one computing while the other reads: at best, S = 8, 5 GB, 3.4 GB/s: chapters 31 to 44, Python 17 to 21, unrelated 12 to 15, profiles 44 to 47. The fixed weights are then read twice for the same words, so it loses wherever a pass waits less than about 53 ms, that is at 8 GB for all but unrelated replies and Python.

## With the room the streams themselves take (5 GB)

Both tables above leave it out; these figures replace them for 5 GB.

**One more stream takes 177 MB today** [M: resident memory after each of four more new_state(), room for 4,096 words], and about 6 more for 400 words of its own and its logits [C]:

| MB per stream | today | needed when no words are taken back |
|---|---|---|
| state matrices of the 30 linear layers, 32 x 128 x 128 floats each | 126 (two copies) | 63 (one) |
| their updates of the latest 16-word groups | 24 (two groups) | 12 (one) |
| inputs of the short convolutions | 19 (19 words) | 4 (4 words) |
| n-gram convolution, look-ahead, raw index keys, lists | 9 | under 1 |
| attention memory and index, 11 KB a word | 5 | 5 |
| logits | 1 | 1 |
| together | 183 | 85 |

- The second copy, the second group and 15 of the 19 rows only serve to take words back after wrong guesses. A stream without guesses never does. The words stay the same.
- All streams can share the attention blocks of the prompt they begin with (11 KB a word). Not the matrices: they differ after the first 16-word group.
- Matrices on the SSD: no. 63 MB per stream and pass would be read; for 8 streams the room saves about 140 MB a pass and costs 500.
- Every stream reads its own 63 MB of matrices from RAM: 1.5-2.2 ms per word [M, 4 threads], added below (12.4 instead of 10.6 ms per further stream).

tok/s of all streams together, S = 1 / 2 / 4 / 8 [C from R]:

| | SSD | room not counted | 183 MB each | 85 MB each |
|---|---|---|---|---|
| chapters | 3.4 GB/s | 15 / 22 / 28 / 31 | 15 / 21 / 22 / 17 | 15 / 22 / 26 / 25 |
| | 7 GB/s | 17 / 27 / 38 / 46 | 17 / 26 / 32 / 28 | 17 / 27 / 35 / 37 |
| profiles | 3.4 GB/s | 16 / 25 / 35 / 44 | 16 / 24 / 29 / 25 | 16 / 25 / 33 / 35 |
| | 7 GB/s | 18 / 29 / 43 / 57 | 18 / 28 / 38 / 37 | 18 / 29 / 40 / 48 |
| Python module | 3.4 GB/s | 11 / 14 / 15 / 17 | 11 / 13 / 13 / 11 | 11 / 14 / 14 / 14 |
| | 7 GB/s | 14 / 20 / 25 / 28 | 14 / 19 / 21 / 19 | 14 / 20 / 23 / 24 |
| unrelated | 3.4 GB/s | 11 / 13 / 13 / 12 | 11 / 13 / 11 / 9 | 11 / 13 / 13 / 11 |
| | 7 GB/s | 15 / 20 / 22 / 22 | 15 / 19 / 19 / 16 | 15 / 20 / 21 / 19 |

Places for experts with 183 MB each: 1,828 / 1,691 / 1,417 / 868; with 85: 1,828 / 1,833 / 1,706 / 1,451 (the first stream then gives back 92 MB as well, so S = 2 costs nothing).
