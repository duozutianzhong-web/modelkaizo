# Handover: overhead (everything except expert matrices and SSD reads)

State: **nothing measured by me on the real model, nothing committed.** The lock queue (45 waiting) let neither the profiling build nor a model run through.
`overhead.patch` = new thread pool only (threadpool.h/.cpp). It passes a syntax check; it has never been linked, run, tested or timed.
Based on 9aa5204; claude/gifted-cerf-1ux70l was at c6ecc7b at handover, so rebase.

## Numbers available
Not mine: `$S/ab1_k10.t`, older binary k10, --ram 12, one-token passes (--most 0 --echo 0), p_code, ms/token of the first run:
total 90.6 = linear 25.6, attention 9.2, moe 29.3, mix 13.0, ngram 1.3, head 10.8. So about 60 of 90 ms are outside the experts.

Weights read per one-token pass (from the pack directory; sizes exact, sums mine):
| part | MB each | per pass |
|---|---|---|
| linear layer: qkv_gate 17.7 (K5), out 8.9 (B8), state S 2.1 (float) | 28.7 | x30 = 860 |
| head (K6, 248320 x 2048) | 417 | 417 |
| mix: down 272x8192 2.4, up 8192x256 2.2 (B8) | 4.6 | x81 = 370 |
| attention: q 17.8, o 8.9, k+v 2.2, index q+k 2.6 | 31.5 | x10 = 315 |
| router 1.05 (BF16) + shared expert 2.2 | 3.3 | x40 = 130 |

About 2.1GB before any expert. At the 47GB/s in the README that is 45 ms, so coordination can only win the difference; my estimate is 5-8 of 90 ms, unproven.
Shapes: 16 k-heads, 32 v-heads of 128; 4 streams of 2048; 16 attention heads x 256.

## Time line from reading the code (not timed)
About 18 parallel sections per linear layer: mix 4 (norm, down, up, gate) x2; linear 6 (qkvz, ba, conv, 16 k-heads, 32 v-heads, out); add_streams 2; router, experts.
Serial on the first thread, others spinning:
- quantize of mix input (8192 floats x n when n=1), of lo, and of the linear layer's x **twice** (once for qkvz, once for ba)
- linear: settle() memmove of 3 rows x 32KB, then memcpy of 3+n rows of 32KB, every layer and pass; k-row copies at the end
- ple: 9+n rows of 32KB copied twice, plus settle_ple
- moe with n=1: softmax/top-8, lists, and the sum of 9 expert outputs (pool.split(1) runs inline)
- attention: sigmoid gate loop; view() builds up to 2048 `Seen` (48 bytes) per token; look() costs 2 sections **per token**, not per pass
- Decoder::pick scans 248320 logits per token

Uneven shares:
- mm_ready grain = groups / (4 x threads): about 1.1MB for qkvz and **26MB for the head**. A disturbed thread can only be helped in pieces that large.
- mix down has 17 groups: 5/4/4/4 on 4 threads. Group 17 holds only the inject rows, which `up` does not need.
- `split` is static, bad for hybrid cores.

## What the patch does
- epoch, fn and arg on one cache line; workers sleep with atomic wait instead of mutex + condition variable
- idle spin set by time (100 us, calibrated at start) instead of 30000 pauses, whose length depends on the CPU
- `split` now goes through `spread` (work stealing). f may be called several times per thread; I found no caller that relies on one call, but check.
To check: 100 us is a guess. If serial gaps are longer, workers sleep and wake all the time. `spread` also adds a look at every other thread's range at the end of each small section.

## Planned next, in this order
1. Run the profile below first; it decides whether the rest is worth it.
2. mm_ready grain by bytes (64-128KB). Smallest change. With n >= 5 `several()` has a set-up per call, so keep at least about 8 groups there.
3. mix in 3 sections: (norm + quantize per stream) -> (down groups 0-15) -> (tiles of 64 channels: up for 4 streams, gate_mean, quantize for the next layer; group 17 as an extra tile). gate_mean needs a separate stride argument.
4. linear in 3 sections: (tiles of 128 rows: qkvz, conv, l2_norm, history; ba as an extra tile) -> (32 v-heads with quantize of lo) -> (out + add_streams). Quantize works per block of 32, so it can be filled piecewise; mind `pad` in small models.
   History: keep the start row in the state and move rows only when the buffer is full (same RAM); save() must still write the 3 current rows.
   Trap: k rows of group g0+1 overwrite the slot of g0-1, which a pending fold still reads (only if P%16 == 0 and n > 16).
5. attention: q, ixq, k, v, ixk as one product list; look() for all tokens of a pass in 2 sections; units >= threads.
6. moe: router inside the experts' region, next to the shared expert; sum + add_streams per channel tile.
Row 0 of ahead_store repeats what guess(0) computed (input, mix, k, v, index key); reuse saves about 11MB only when n = 1.

## Considered, not tried
Exact head screening with Cauchy-Schwarz bounds: with the top 2 bits the leftover is about 1/3 of a row's norm (estimate), and sampling needs the 20th best exactly, so I expect little. Not tested on real hidden states.
Huge pages are already requested in platform.cpp.

## Commands
Profiling copy (rdtsc per section and thread, serial gaps, waits inside the experts' region; keeps the worktree clean):
`python3 $S/overhead/prof/patch.py WORKTREE/engine/src $S/overhead/prof/engine/src`, configure and build $S/overhead/prof/engine, copy the binary to $S/overhead/prof0, then
`$S/run_model.sh 100 $S/overhead/prof/run1.sh $S/overhead/prof0 $S/overhead/p0` -> p0.one (one-token passes), p0.many (per step).
The patched files pass a syntax check only. It replaces text of the old threadpool.*, so it fits the unpatched pool, not mine. TSC rate is fixed at 2.3GHz in it.
Also profile with p2k.txt: attention over 2048 tokens does not show with the 44-token prompts.
Pool microbenchmark: `$S/overhead/t/pb.cpp` (time and CPUs used per region, old against new pool). Matrix list: `$S/overhead/t/ls.txt`.
