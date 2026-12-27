# Reading a long question at 5 GB

27 December 2026, main 12f6b90 plus counters, 4 threads of the cloud machine, cold start. No recorded question with search results was found, so one was put together (ask.py): 10 passages, Japanese and English by turns, 5,693 tokens. [M], one run per row unless said (run.txt).

Seconds per 1,000 tokens:

| | piece | whole question, s | per 1,000 | waiting for the SSD | experts, calculating | linear | attention | mixing | GB read | an expert is read, on average |
|---|---|---|---|---|---|---|---|---|---|---|
| AVX-512 | 256 | 112 | 19.7 | 7.4 | 4.4 | 3.2 | 2.2 | 1.8 | 165 | 13 times |
| | 512 | 95 | 16.6 | 6.1 | 3.6 | 3.0 | 2.1 | 1.6 | 100 | 8 |
| | 1,024 | 74 | 13.0 | 3.1 | 3.1 | 2.9 | 2.1 | 1.5 | 58 | 4.6 |
| | **2,048 (today)** | 65-68, 5 runs | 11.6 | 1.2 | 3.3 | 3.1 | 2.2 | 1.6 | 32 | 2.6 |
| | 4,096 | 64 | 11.3 | 1.0 | 3.2 | 3.1 | 2.2 | 1.6 | 22 | 1.8 |
| | all at once | 59-63, 3 runs | 10.7 | .4 | 3.2 | 3.2 | 2.3 | 1.7 | 12.5 | 1 |
| AVX2 | 256 | 152 | 26.7 | 5.5 | 8.1 | 5.9 | 3.7 | 3.0 | 165 | 13 |
| | 512 | 138 | 24.2 | 5.0 | 6.8 | 5.7 | 3.6 | 2.7 | 100 | 8 |
| | 1,024 | 120 | 21.0 | 2.7 | 6.1 | 5.6 | 3.6 | 2.6 | 58 | 4.6 |
| | **2,048 (today)** | 108-117, 3 runs | 19.9 | 1.2 | 6.4 | 5.9 | 3.8 | 2.8 | 32 | 2.6 |
| | 4,096 | 115 | 20.2 | .7 | 6.4 | 6.0 | 3.9 | 2.8 | 22 | 1.8 |
| | all at once | 109 | 19.1 | .0 | 6.1 | 5.9 | 3.8 | 2.8 | 12.5 | 1 |

- **Not the SSD: 90-94% of today's time is calculating**, on all four threads. More RAM would save at most 7 s here.
- A piece needs nearly every expert of a layer: 9,564 of the 10,240 are used, and each piece reads most of them again.
- Where the processor is (profile, 2,048): AVX-512 about 67%, AVX2 about 72% in the matrix products; attention over the keys and values 10%, folding and reading the state of the linear layers 4%.
- All at once: the same 80 words afterwards, peak RSS 4.96 GB as today, writing afterwards as fast (9.8 / 10.7 against 10.6 / 9.6 tok/s).
- Reading the next layer's experts ahead (foresee() refuses pieces over 256 tokens) could save at most the wait: 7 s with today's pieces, 2 s after the larger pieces.
