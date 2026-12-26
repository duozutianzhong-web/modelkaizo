# storage: fewer and shorter waits for the SSD (handover, 26 Dec, base c6ecc7b)

State: nothing committed. storage.patch holds an UNTESTED (not even compiled) change plus my analysis scripts. My own trace run never got
the machine, so there is NO new timing measurement from me: no hits, MB per token, share of waiting, queue depth or lead time of reads
measured in this task. Numbers below are marked with where they come from.

## RAM at --ram 5 (decimal GB; calculated from the code and the file directory)
| part | MB |
|---|---|
| resident weights | 2127 (qkv_gate K5 531, output head K6 417, ssm_out B8 267, attn_q 178, the four hc_* mixes 368, router BF 43, shared experts 91) |
| linear-attention states | 173, of which 63 are the older copy S[cur^1], needed only between crossing a group and accept() |
| attention memory (kv_ram) | 105, filled only from about 9300 tokens on (45 KB per 4 tokens over 11 layers) |
| index | 15 at ctx 32768 |
| "work" reserve in open_weights | 168 |
| expert cache | 2412 = 1803 slots |
Peak RSS in an earlier run (ev.txt, 202 tokens, text): 4.87-4.88 GB, so about 120 MB of the budget were never used. Part of that is the
unfilled attention memory; how much is work reserve is not separated yet (look at smaps).
Resident matrices are already at source density (Q8_0 8.5, Q5_K 5.63, Q6_K 6.56 bits): nothing to gain there.
Experts: 24 layers of 1253376 bytes, 16 of 1368064, look-ahead layer 2211840 -> three separate pools; the look-ahead pool gets about 72 slots.

Earlier run, same file: 84.9% hits, 99 MB/token, 13.1 of 68.1 ms/token waiting, 14.7 tok/s. At 2 GB/s 99 MB are about 50 ms, so the SSD
would be busy some 70% of the time: overlap can win at most the 13 ms, beyond that only fewer bytes help.

## Offline results (old trace $S/t_code.bin: ONE code prompt, 329 tokens, 93 passes, look-ahead layer left out; includes the cold start)
Reads per token with today's rule (8 + 0.3 x 128 tokens, near 1):
| slots | 192 | 300 | 430 | 520 | 700 | 1000 | 1300 | 1600 | 1800 | 2000 | 2200 |
|---|---|---|---|---|---|---|---|---|---|---|---|
| reads | 183 | 165 | 148 | 138 | 120 | 96 | 79 | 66 | 58 | 52 | 47 |
- Around 1800 slots reads fall about in proportion to the slots gained (+8% slots, -8% reads). 200 MB more cache at 5GB would be about -8%.
- 1803 slots: old single 32-token memory 60.1, today's rule 58.1, optimum that knows the future (Belady) 33.0. 1000 slots: 98.9 / 96.3 / 63.1.
  The gap is large, but earlier attempts to close it (learned rules, near misses, combined signals) are on the rejected list.
- If rejected guesses were never computed: 48.3 instead of 58.1 (-17%). This is an oracle bound, not a method.
- Counting only accepted tokens as use is worse (60.0 against 58.1).
- Router estimate k layers ahead, clear 1.3: finds 43/39/36/31/24% of the experts and is right 95/89/84/77/63% of the time for k = 0/1/2/4/8.
  Over ALL experts; for those missing in the cache it will be lower, not measured.

## 3GB: the largest find (calculated with a3.py, not measured)
WeightStore::load() reserves lend = 298 MB (128 MB + 2048 x 80000) for long passes on top of the least cache of 322 MB. At 3GB that pushes 8
layers out of RAM, which are then read on every pass: 325 MB per pass while writing, only to have room for reading prompts.
| budget | lend | streamed layers | MB per pass | expert cache |
|---|---|---|---|---|
| 3.0 | 298 (now) | 8 | 325 | 627 MB |
| 3.0 | 0 | 0 | 0 | 412 MB |
| 2.6 | 298 (now) | 20 | 878 | 672 MB |
| 2.6 | 0 | 10 | 441 | 337 MB |
From 3.5GB on nothing is streamed and lend makes no difference. With the table above, 3GB would go from about 980 to about 750 MB per pass
(-23%), and to about 690 with 200 MB more cache. An estimate from two models put together, on one short code trace.

## The patch (engine part, never compiled or run)
Long passes (n > 64) take work space from the expert cache as now; if it has none to spare, the last layers' matrices leave the RAM
(madvise DONTNEED / MEM_DECOMMIT, so pointers stay valid), are read back in use(layer) and dropped again after it, and give_back() reads
them back asynchronously. Then load() need not reserve lend. New: platform big_drop/big_back, WeightStore Kept/spare/drop/bring_back;
Work::~Work frees own buffers over 1 MB. Cost: about 400 MB of extra reads per 2048-token pass, against about 13 GB of experts.
Check first: output equal for a prompt over 64 tokens at 3GB and 2.6GB; peak RSS during such a prompt; a long pass right after a long pass;
an exception inside a pass; Windows decommit; that every model calls use(layer) before touching a layer's matrices; load() when layers are
streamed as well. Helper 1 (compact experts) and helper 2 (long prompts) touch the same code.

## Failed / not done
- No trace recorded: the queue for the big model never reached me. The simulator (sim.cpp) was never compiled either.
- Not looked at beyond reading the code: merged reads, file layout, part-wise expert reads. No measurement for or against them.

## Next steps
1. Compile and test the patch; measure 3GB old/new, MB per token and tok/s.
2. Record the traces (below), then run sim.cpp: pool sizes, one pool, look-ahead slots, third memory, Belady on text AND code, 1500 tokens.
3. Cut the work reserve to what smaps shows; lend the unfilled attention memory to the experts until the conversation needs it (up to 80 MB).
4. In moe() threads wait for the next job in line, even if another expert has arrived meanwhile: take whichever is ready. Then start gate
   and up while down is still being read. Use T_WAIT0/T_WAIT1/T_IO/T_LOAD of the trace to see first how much there is to win.
5. Reads one layer ahead only while the SSD is idle; the right rate for MISSING experts decides.

## Commands
Apply: `git apply storage.patch` (engine change plus tools under storage-tools/, which are not meant for the repository).
Tracing build: apply `storage-tools/trace.patch` with `patch -p1` to a separate copy of engine/ and web/ from the UNPATCHED base, build, then
`MK_ISA=avx512 MK_TRACE=out.tr modelkaizo eval MODEL --ids p_ja.txt --gen 1300 --ram 5`. Events: 12 bytes {u32 us, u16 type, u16 aux, i32 key}.
The file is mapped, so it survives a timeout but is then 144 MB long with zeros at the end.
`python3 sizes.py MODEL > sizes.txt; g++ -O3 -march=native -std=c++20 -pthread sim.cpp -o sim; ./sim out.tr 100` (path of sizes.txt is fixed in sim.cpp).
`dir.py MODEL` lists matrices by format and size; `a3.py` layers streamed by budget; `a1.py`, `ana1.py` need $S/ana.py, $S/bel.py and $S/t_code.bin (11 MB), which others left on the first machine and are not in the patch.
