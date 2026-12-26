# AVX2 / AVX-VNNI: experts compact or expanded in RAM

State: NOT committed. `avx2-memory.patch` (against claude/gifted-cerf-1ux70l) holds the rule described below. It has NEVER BEEN COMPILED or run: the build waited in the queue until the time was up. Expect compile errors. Based on b489277.

## The question
AVX-512 computes from the codebook layouts (D3, Y3) as fast as from others and keeps experts as they are on disk. AVX2/AVX-VNNI expand them to N4 when loaded (`native_books=false`): faster to compute, but fewer fit. Qwen4 experts: 24 layers 1,253,376 -> 1,695,744 bytes, 16 layers 1,368,064 -> 1,695,744, look-ahead block unchanged (2,211,840). All: 13.87 GB compact, 17.93 GB expanded. `--ram 5` leaves 2.41 GB for experts: 1803 slots compact, 1402 expanded.

## Measured
1. Cost of one expert (gate, up, down), us of one core, cold in cache, medians over 6 layers, one noisy run (`h1_bench.cpp`):
   | | expanding | 1 input, compact/expanded | 2 inputs | 3 inputs | 8 inputs |
   |---|---|---|---|---|---|
   | avx2 | 453 | 477/312 | 580/342 | 701/528 | 1383/822 |
   | avxvnni | 433 | 401/202 | 322/211 | 357/316 | 813/478 |
   So computing from the compact form costs very roughly 40-240 us of a core more per use with 1 to 3 inputs; expanding costs about 440 us per expert read.
2. Earlier, quiet machine, avx2, old (bins/k18) against always compact (bins/nat2), same output:
   | | MB/token | SSD wait ms | tok/s |
   |---|---|---|---|
   | 5GB code | 128 -> 99 | 20 -> 8 | 10.3-10.6 -> 10.7-12.9 |
   | 5GB text | 83 -> 68 | 13.5 -> 4 | 8.1-9.0 -> 8.1-9.5 |
   | 8GB code | 49 -> 36 | | 14.6/11.2 -> 11.9/11.0 (slower) |
3. Today, 5GB code, avx2: one run each at a load of 6-9 from other helpers, so the speeds (5.2, 10.6, 5.5 tok/s for old, lazy, compact) say nothing. Greedy ids of 150 tokens equal in all three (dfadd4c5), peak RSS 4.89-4.90 GB.
4. Cache simulated on recorded expert use (`sim.cpp`), missing experts per token that was run, guesses included (not per token written, so not comparable with MB above):
   | GB for experts | code expanded/compact | text expanded/compact |
   |---|---|---|
   | 1.3 | 97.1/85.0 | 65.4/53.3 |
   | 2.41 (= --ram 5) | 63.5/49.9 | 34.9/27.4 |
   | 3.4 | 44.5/33.1 | 24.2/18.7 |
   | 5.4 (= --ram 8, estimated) | 24.2/17.2 | 14.2/12.1 |
   | 9.4 | 13.6/13.4 | 11.3/11.3 |
   Limits: two prompts, 150 tokens each; the text recording may lack its end; a floor of 11-13 comes from first uses in such short recordings; read-ahead is not simulated.

## What follows from it
- With 0.5 ms of visible waiting per missing expert (assumed; item 2 gives 0.55 for code, 0.83 for text) and 190-250 us per use, extra cost in ms per token run, expanded/compact. Code: 37.1/34.4 at 2.41 GB, 26.7/26.0 at 3.4, 15.4/18.1 at 5.4. Text: 37.5/35.5 at 1.3 GB, 21.0/22.6 at 2.41. So the limit is between 3.4 and 5.4 GB for code and between 1.3 and 2.41 for text. "Expanded" is here the variant that expands only after repeated use, which at small budgets is somewhat better than the current code.
- Not worth it: a mixed cache (hot experts expanded in a part of their own, 10-70% tried): at best about 1 ms per token better than the better of the two pure forms, for much more code. Simulated only.
- Not worth it: expanding only after the second or third use. It helps at small budgets, where compact is the better choice anyway, and is no gain at 8GB. Prototype worked (same ids), was removed.

## The rule in the patch
`WeightStore::compact_pays`: at start 24 experts are read to time the SSD, 4 of them are expanded and computed both ways. Compact is chosen if
1.5 * (compact - expanded time) / threads < missing(expanded) * (expanding / threads + reading) - missing(compact) * reading, with missing(share that fits) = exp(-7.5 * share).
By hand with the medians above, 4 threads and 0.62 ms per read (1.3 MB at 2.1 GB/s): 5GB compact, 8GB and 12GB expanded, on both instruction sets; the limit is near 6GB. Models without codebook formats always stay compact, which also saves a copy per expert read.

## Weak points and open questions
- The 7.5 fits the code recording (7.4 at 1803 slots); text misses less (about 10). The factor 1.5 is a judgement, not a measurement.
- 5GB text on avx2 may gain nothing. Measure it first; "never slower than now" is not shown.
- Reading long prompts: compact experts are expanded again for every 16 inputs (`Job` in `Model::moe`), so reading may be slower. Not measured.
- The choice rests on a timing at start, so near the limit it can differ from start to start (output does not).
- --ram 8 and above could not be run here (limit 6). Windows not tried.

## Next steps
1. Build the patch; print what was chosen; ids and RSS at 3, 5, 8 GB, avx2 and avxvnni, against the current version.
2. Alternate old/new, 5 times, 300 tokens, code and two texts, 3/5/6/8 GB; then p2k.txt for reading.
3. If text at 5GB is not faster, raise the 1.5 or fit the curve on longer recordings.

## Files and commands (S = scratchpad)
- avx2-memory/ next to this file: sim.cpp, sizes.txt, p_code.trace, g4.trace; `g++ -O2 -std=c++20 sim.cpp -o sim; ./sim p_code.trace 1.3 2.41 5.4` in that folder (W=ms per missing expert, VNNI=1)
- avx2-memory/h1_bench.cpp: needs -I engine/src and libmk.a; `MK_ISA=avx2 ./h1_bench MODEL`
- `MK_ISA=avx2 modelkaizo eval MODEL --ids $S/p_code.txt --gen 150 --ram 5 --temp 0`; avx2-memory/one.sh runs several versions in turn (adapt its paths)
- Recording: print layer and id:inputs in `WeightStore::acquire`, one line per call.
