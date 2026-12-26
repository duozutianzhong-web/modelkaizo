# Hand-over: self-adjustment to the PC (helper "autotune")

State: the code is written and rebased onto claude/gifted-cerf-1ux70l at 68898f6 (branch worktree-agent-a3b33d08332724540, four wip commits, HEAD 9fc2ed4; the same as autotune.patch). It is **not ready to merge**: the tiny tests and `selftest` have never been run with it, and the state after the last rebase has not been compiled.

## Aim
Without options the engine should be fast and polite on every PC: threads and RAM chosen from facts and from short measurements while working; one option for a quiet mode, with its cost in speed; output identical whatever is chosen.

## What the patch does
- New `machine.h/.cpp`: `cores()` (affinity, SMT, fast/slow cores), `cpu_limit()` and `total_ram_bytes()` (container limits, cgroup v1 and v2), `free_ram_bytes()`, `ram_budget()` (60%), `ram_ready()` (how much of that is free now), `cpu_seconds()`, `give_way(quiet)` (priority). `system_load.cpp` uses these instead of its own copies.
- Class `Pace` chooses the threads for each pass. (1) It starts with all cores, minus one if that would occupy every processor. (2) Every 0.5 s it looks how many processors other programs keep busy and leaves those alone, within long passes too. (3) While writing it tries a neighbouring number in turns (ABBA, 8 to 160 passes); a step up must bring 3%, a step down may cost 3%; without success it rests 256 passes, later up to 4096. (4) If its own threads hardly wait for a processor (schedstat, Linux only), it now and then tries whether the others mind at all.
- `--quiet`: at most half of the cores, nice 15 / idle class. Default: nice 5 / below normal, and Windows power throttling off.
- RAM: 60% without `--ram` (the old upper limit of 18 GiB is gone; the cache never exceeds all experts). If less is free, the expert cache starts smaller. `Model::make_room()` shrinks it when free RAM is below 5% and grows it by 256 MB per second above 12.5%; it runs before every pass and every 2 s while the server is idle, also with `--ram`.
- `report` prints CPU time per token; the monitor's thread count is live; run.py uses another thread number per instruction set; selftest has a check "the amount of RAM does not matter".

## Measured
4 virtual CPUs, one thread per core; the machine is shared, so noise is large. No timing had three clean rounds.

Granite 1B, tok/s while writing 99 tokens next to another program using L processors (two rounds, build of 08:58; `ad` = adapt.sh). P: the guard reported a pause just before or during this run, ignore it.
| L | old | new | --quiet |
|---|---|---|---|
| 0 | 5.1 P / 85.9 | 79.7 / 88.0 | 5.2 P / 65.0 |
| 0.1 | 3.0 P / 55.8 | 57.6 / 63.8 | 62.5 / 58.3 |
| 0.3 | 41.9 / 47.6 | 69.1 / 69.7 | 48.1 / 62.9 |
| 1 | 6.4 / 9.2 | 71.6 / 51.5 | 54.4 / 59.8 |

CPU ms per token at L = 0: old 41, new 36, quiet 29; at L = 1: 258/239, 33/33, 30/31. The other program kept 83-88% (old) and 94-97% (new) of its speed at L = 1.
- Container with 2 processors' time (build of 08:38): old 10.8 / 11.1, new 48.5 / 32.4 tok/s. With 1: 9.3 / 6.1 against 34.6 / 37.0. In a 2 GB container it ran, and also when a neighbour took 700 MB for 4 s; that the cache really shrank then was not checked.
- Big model at 5 GB, old binary, once per thread number, 60 tokens: 1: 5.6 tok/s, 174 CPU ms per token; 2: 9.1, 198; 3: 10.6, 226; 4: 5.7, 429.
- Big model, old / new / quiet, 119 tokens: 8.13 / 7.47 / 7.27, then 15.02 / 7.15 / 7.16. **The new default lost both rounds, clearly in the second.** The published server had started and was computing during that period, so this may be disturbance, but I have not shown that. It must be repeated; the new cpu.py also prints SSD waiting and what others used. Same ids (1aefc6) in all six.
- Reading 512 tokens, big model, three rounds: 4 threads 66.3 (median), 3 threads 62.0 tok/s, equal CPU time. So long passes keep all cores.
- `sim.cpp` (made-up speed curves, not real PCs): within 0.1-2.3% of the best number over 6000 passes, 0-16% in the first 200.

Tests: test_kernels, test_chat_format, test_async_read 3, test_web_search, test_system_load passed at 08:42; machine, layers and main changed afterwards. Windows: platform, weight_store, layers and system_load compiled then, machine.cpp at 08:58; nothing has been run there.

## Decisions
- Fork-join waits for its slowest thread, so sharing one processor costs far more than leaving it free. That is why busy processors are left alone.
- SSD speed is not measured separately: trials time whole passes including the wait. The batch size stays 2048. I did not test alternatives for either.
- The choice is not kept between runs: learning takes about 24-160 passes per step.
- The context length depends on total, not free RAM, because saved conversations depend on it.

## Did not work
Raising the budget later by calling load() again (reverted; only the expert cache is elastic). The thread trial with a 1% allowance wandered when numbers were equally fast (now 3%). hurt.cpp was meant to show the effect of low-priority neighbours, but 1.5-2 processors of foreign load made it useless, so rule (4) above has no measurement behind it. If adapt.sh "i4" shows no gain, remove it (waited(), looks_, doubt_, queued_).

## Next steps
1. Build; unit tests; run.py 1/3, 2/3, 3/3 (tiny.sh uses port 8205); selftest.
2. Big model, old / new / quiet, at least 3 clean rounds: `run_model.sh 170 ./cmp.sh 2 IDS 120 "old|BIN|--ram 5" "new|BIN|--ram 5" "quiet|BIN|--ram 5 --quiet"`. If the new default is really slower, look at SSD waiting first, then start with all cores.
3. adapt.sh "2 4 i4" (i4: four threads of the idle class), then decide on rule (4).
4. Ids of 100 tokens old = new for one text and one code prompt at 5 GB, avx512 and avx2 (MK_ISA=avx2). Peak RSS was 4.89 GB so far.
5. Show with group.sh that the cache shrinks and grows. winb.sh and winr.sh build and run the Windows program under wine.
6. README: add the cost of `--quiet` (Granite on the idle machine, one clean round: 65 against 88 tok/s; the big model is still missing).
7. Squash into two commits: threads, quiet mode and machine; RAM. The helper "model-switch" uses ram_budget() and ram_ready(): keep the names. overhead.patch (thread pool) and storage.patch may touch the same places; I did not check.

## Scripts (autotune/)
Paths inside point to my folder, worktree and $S/bins/w4 (old binary); adapt them. cpu.py: speed, CPU, SSD, others' load and a hash of the ids per run. load.c: busy load (`gcc -O2 -pthread load.c -o load2`). Granite needs `--ram 2 --ctx 2048`. ids_512.txt was the first 512 ids of $S/p2k.txt. Not included: ids_long.txt for read.sh, 3000 ids of a longer text.

Faults in other parts: none found.
