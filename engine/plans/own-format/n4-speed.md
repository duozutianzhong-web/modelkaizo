# The fixed layers in N4: speed measured

27 December 2026, main 12f6b90, --ram 5, 4 threads of the cloud machine, disk .8-2.1 GB/s in direct reads of one thread. Today's fixed matrices written anew, experts as today. Runs alternate; AVX2 4 rounds, AVX-512 2. x today by mean time per word [M].

- **Small:** qkv_gate, ssm_out, head and attn_q in N4: 1,679 instead of 2,127 MB, 2,197 places for experts instead of 1,828.
- **Full:** all fixed layers but routers, indexer and n-gram in N4: 2,397 places.

| | | own text, 100 words, temperature 0: text / code | mean | the same 300 words, one a pass: text / code | mean |
|---|---|---|---|---|---|
| **Small** | AVX2 | 1.01 / 1.19 | **1.10** | 1.09 / 1.09 | **1.09** |
| | AVX-512 | 1.11 / 1.25 | 1.18 | 1.08 / 1.14 | 1.11 |
| Full | AVX2 | 1.10 / 1.18 | 1.14 | 1.20 / 1.17 | 1.19 |
| | AVX-512 | 1.19 / 1.37 | 1.28 | 1.23 / 1.19 | 1.21 |

- The four AVX2 rounds of the small one: .98, 1.16, 1.15, 1.11. In the first the machine was slower (the mixing, whose weights are today's, took up to 20% longer); divided by the time of the mixing the given words come to 1.08.
- Given words leave out the output head, which is computed only once there: about 1% more for both packs.
- MB read per word, given words, small: -16%; full: -21%. Peak RSS 4.95-4.96 GB as today.
- Own text differs from pack to pack, and with it the share of right guesses (code 4.5 tokens per step today, 3.5 small): the given words are the fairer comparison.

**Verdict:** the rule fixed beforehand was +12% on AVX2 for the small pack, since the full one is not near enough to the original. 9-10%: closed.
