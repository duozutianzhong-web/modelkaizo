# What the waits for the SSD are made of, and what each cure would give

27 December 2026, main 12f6b90, 5 GB, AVX-512, 4 threads, given words (Japanese text / Python), counted from word 100 to 300. [M] unless marked. One round, except a second one for some rows of one word a pass; the machine was slow that night (the same words ran 30% faster the evening before) and its speed changed between runs: trust the counts and MB, take ms as +-10%.
A first run wrote down which experts every pass needs; a second run of the same words was given that knowledge.

**Experts that are not ready when they are needed, per pass**

| | 1 word | 4 words |
|---|---|---|
| all | 51.5 / 44.4 | 188.5 / 169.5 |
| late: asked for, still being read | 20 / 10% | 29 / 17% |
| never asked for, never in RAM before | 16 / 23% | 16 / 23% |
| never asked for, thrown out earlier | 64 / 67% | 56 / 60% |

**What a perfect cure would give**, ms per pass (today 89 / 72 with one word, 158 / 147 with four)

| Cure | 1 word | 4 words | MB read |
|---|---|---|---|
| all names right, asked for where today's guess is made | 62 / 53 | 130 / 116 | -4% |
| the same one layer earlier (nothing late) | 58 / 50 | 134 / 117 | -1 to +5% |
| what is needed last leaves first | 81 / 58 | 107 / 104 | -42 to -49% |
| both, one layer earlier | 48 / 47 | 85 / 81 | -45 to -50% |
| 6 GB instead of 5 | 66 / 61 | 116 / 116 | -31 to -36% |
| 12.5 GB | 52 / 51 | 80 / 85 | -75 to -81% |

**How much of it can be had**

- *Names.* Asking for less certain ones (the constant 1.3 lowered) finds more and reads more: 1.15 +7 to +11% MB, ms -13 / -2% (1 word), +3 / +5% (4 words); 1.0 +43 to +79% MB, up to +34% ms. 1.3 stays.
- *What leaves the cache* [R: 703 Japanese and 1,700 Python words, replayed]. 11 other mixtures of counts that fade over 3 to 2,048 words, least recently used, the frequency in another text: none better in both texts (-5% to +29% MB; the only gain, less weight on the long count, -5% in Japanese at one word, turns to +1 / +3% at four). Knowing the experts of the next 1 / 4 / 16 words exactly would save 3-7 / 9-15 / 22-32% of the MB, of 64 words all there is, 38-50%. So no rule that only knows the past gets near it.
- *Room.* 5 / 10 / 20 / 50% more slots read 5 / 9-11 / 17-21 / 36-44% less [R]. This is the only cure that can be had.
