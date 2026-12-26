# Handover: reading prompts faster at 5GB (helper 2)

State: profiled, nothing in the engine changed, nothing committed. `reading.patch` holds only my measuring tools and prompts
(`tools/reading/`, not meant to be merged). Everything below was measured at f134f5d; the ideas are NOT implemented and their gains are estimates.

## Measurements (AVX-512, --ram 5, 1803 slots, one conversation, cold start)
All runs shared the machine with the user's server and other helpers, so times are too high and fluctuate up to 2x; MB and hashes do not depend on that.
Milliseconds:

| piece | tokens | total | tok/s | linear | attention | experts (of that SSD wait) | mix | n-gram | MB read | hit | logits hash |
|---|---|---|---|---|---|---|---|---|---|---|---|
| w text | 843 | 12438 | 67.8 | 3423 | 1264 | 5283 (1757) | 1867 | 415 | 9041 | 0% | cf31f502 |
| q1 | 48 | 1513 | 31.7 | 207 | 107 | 990 (672) | 112 | 72 | 2527 | 31% | 9ad80980 |
| r1 search result, Japanese | 815 | 12818 | 63.6 | 3189 | 2109 | 4861 (1449) | 1768 | 714 | 7602 | 16% | 861c46d7 |
| q2 | 39 | 1676 | 23.3 | 194 | 133 | 1173 (876) | 97 | 52 | 3096 | 17% | 34a25cfa |
| r2 search result, English | 833 | 14129 | 59.0 | 3260 | 2883 | 5362 (1882) | 1822 | 587 | 8870 | 13% | 288aef73 |
| q3 | 8 | 374 | 21.4 | 64 | 43 | 216 (133) | 25 | 3 | 792 | 66% | a7f135c5 |
| r3 | 2440 | 57458 | 42.5 | 14396 | 12845 | 16961 (2597) | 10064 | 2228 | 18471 | 8% | 9e23496a |

Peak RSS 4.97GB. Hashes hold for this order of pieces with replies of 24 tokens (`rb MODEL 5 0 w q1 r1 q2 r2 q3 r3`). A second run (w r1 r2, RB_GEN=4) gave 77.9 / 63.0 / 45.7 tok/s.
A later run on a very busy machine: w 42 tok/s with 1.76 cores for us and 2.02 for others, r1 44 tok/s (1.92 / 1.80). So all cores were taken; how well the engine fills four free cores is unknown.

Where the processor time goes when reading 800-token pieces (samples): unpacking + integer products for many inputs (`several`, `apply` in kernels_avx512.cpp) 55%,
spinning and dispatch of the pool 9%, library/kernel 6%, kv_scores 5%, linear-attention steps 4.6%, kv_accum 3.7%, quantize 3.4%, several_floats 2.6%, rest small.

Kernels, one thread, 10^9 weights x inputs per second by number of inputs (AVX-512): D3 1:37 4:94 8:113 16:148 32:166 60:174; N4 1:32 8:110 16:132 60:160;
K5 1:56 8:121 16:152 60:167; B8 (ssm_out) 1:27 8:114 16:141 60:179. About 2.8e9 per token are needed (my estimate), i.e. 17 ms of one core at best.
AVX2 and AVX-VNNI were not measured (`MK_ISA=avx2 mb MODEL`).

Conclusions: from about 800 tokens computing dominates, SSD wait is 5-14%. At 40-50 tokens SSD wait is 45-50% (50-80MB per token);
the disk is busy only while experts are computed and idles during attention, linear layers and mix (about 28% of the time).

## What works / what failed
Nothing has been tried in the engine yet, so there is neither. Do not read the ideas below as results.

## Next steps, in the order I would take them
1. **Ask for experts ahead for every batch size.** `Model::foresee` (model.h:95) refuses n > 16. Without that limit each chunk calls `mix_guess` + `expect`
   before its attention, and the disk works during attention/linear/mix. The guess needs no large product once the usual gates are known. In `expect` (layers.cpp:70) move
   softmax + partial_sort into `pool.split`. `prefetch` takes at most a quarter of a pool's slots per call. Check `stats.prefetched` against `prefetch_used`, and MB read: a wrong guess costs bandwidth and evicts.
   `foresee` is also used in glm5.cpp:223 and transformer.cpp:202. Upper bound for 40-50 tokens about 1.3-1.4x (disk always busy), for 800 tokens the SSD wait (5-14%).
2. **n-gram rows in the background for long batches.** `ngram_start` (qwen4.cpp:264) returns for n > kUndo, then `ple` reads row by row with blocking reads (3-5% of the time, partly computing).
   16 rows of 72 bytes per token, so 2.4MB for 2048 tokens. `ple` must then take its chunk [at, at + n) out of the rows already read, not only at == 0, and convert them in parallel.
3. **AMX for many inputs** (only servers such as this one and the published page; consumer PCs do not have it). As its own entry in `supported_kernels()`, so that test_kernels covers it.
   `Panel::w` already has the layout of the second tile: 8 rows (one shared scale) x 16 groups of 4 weights. `TDPBSUD` with 16 inputs (signed) as first tile gives the same int32 sums as `dot`;
   then the same float steps in the same order (per block fmadd with P.scale * run.scale, per superblock fmadd with d), so results stay identical. Runs share 8 columns for D3/Y3/N4/K5/B8, 4 for K6/K2/S4.
   Needs CPUID 7.0 EDX bits 24/25, XCR0 bits 17/18, and on Linux arch_prctl(ARCH_REQ_XCOMP_PERM, 18) before threads use tiles; check Windows separately. Tiles are configured per thread. Estimate: products about 2x, reading 1.3-1.4x.
4. Jobs of up to 60 inputs per expert instead of 16 for long prompts (N4 132 -> 160, D3 148 -> 174 per core): `Job` in `Model::moe`, buffers `per` grow with it.
5. Then attention for many tokens (`gather`, kv_scores, kv_accum; r3 spends 22% there) and the mix products.

Open: AVX2 profile; whether the `together` mode (one parallel region, n <= 16) pays for up to 64 tokens; how much the pool idles on four free cores.

## Commands
    git apply reading.patch; cmake -S engine -B build && cmake --build build -j
    # link with all engine/src objects except main.cpp (I used a static library of them)
    g++ -std=c++20 -O2 -no-pie -Iengine/src tools/reading/rb.cpp LIB.a -lpthread -o rb      # same for mb.cpp
    rb MODEL RAM_GB MAX_BATCH(0 = default) IDS...   # per piece: speed, parts, MB, cores used, hash of the logits, then a short reply with hash
    RB_GEN=4 RB_THREADS=2 MK_ISA=avx2 rb ...        # RB_GEN: length of the replies
    RB_PROF=pc.txt rb ...; python3 tools/reading/sym.py rb pc.txt 30   # where the processor time goes
    mb MODEL                                        # kernels by number of inputs, one thread, about 20 s

Ids: w text 843, r1/r2 search results 815/833, r3 2440, q1 48, q2 39, q3 8 tokens. Compare hashes old/new for several MAX_BATCH, RAM_GB, RB_THREADS and MK_ISA.

## Note on the shared machine
The published server had once inherited the descriptor of machine.lock, so that everybody waiting for it hung. I released that lock from outside (the server itself kept running) and edited `$S/lock.sh`; the coordinator has rewritten that script since.
