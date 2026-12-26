# Experts from the SSD, output unchanged: what is new for this engine (2026-12-26)

No engine was built and no model run. **[S]** = my replay of the two recorded runs `tr_code.bin` and `tr_ja.bin` with the present eviction rule (scripts and outputs in `research-storage/`). Only two texts, so read the percentages as rough. **[W]** = waiting calculated from [S], assuming each layer hides 0.75 to 1.5 ms of reading behind other work (from our logs). Papers: read as page or abstract; their gains are on GPUs.

## How much is left at 5GB
| 1803 experts in RAM [S] | code, MB per pass | Japanese, MB per pass |
|---|---|---|
| now | 298 (84 per written token) | 86 (about 48) |
| if the next 40 layers were known | 265 | 82 |
| **best possible, whole future known** | **172 (-42%)** | **50 (-41%)** |
| now, with 2200 experts (+0.5GB) | 241 (-19%) | 67 (-22%) |

- Calculated waiting per written token [W], code / Japanese: 56-70 / 23-35 ms at 1GB/s, 15-26 / 4-11 ms at 2.1GB/s, 1-5 / 0-1 ms at 5GB/s. On a fast home SSD storage is no longer the limit.
- The measured difference between 5GB and 12GB is 23 ms (code) and 21 ms (Japanese) per token. No storage idea can give more than that here.
- Hardly anything of the gap to the optimum can be had from the past: [one replay study](https://arxiv.org/abs/2608.07911) finds a causal predictor worse than the plain rule, [another](https://arxiv.org/abs/2611.15842) needs the next 16 tokens for 96% of the gain.
- Rule of thumb: every 100MB freed for experts saves about 4% of the reads.

## 1. Count a prompt's experts per token, not per pass
**Source:** [DALI](https://arxiv.org/html/2602.03495v1) scores experts by the number of tokens sent to them; [KTransformers](https://github.com/kvcache-ai/ktransformers/blob/main/doc/en/kt-kernel/experts-sched-Tutorial.md) re-places experts during the prompt.
**Mechanism:** `acquire()` adds 1 per pass. After a 400-token prompt, an expert used by 300 tokens is worth as much as one used once, so the wrong ones stay in RAM. Add the fading sum over the tokens instead, as if they had come one by one, and age the statistics before the pass. Passes of up to 16 tokens stay as they are.
**Gain [S], 400-token prompt:** up to token 10 **0.7-0.8GB less** is read (code 1.63 -> 0.82, Japanese 1.04 -> 0.37), up to token 100 1.1-1.4GB less. That is at most 0.5-0.7 s per answer at 2.1GB/s (8% of a 100-token answer, under 2% of 500 tokens), twice that at 1GB/s, 0.2 s at 7GB/s.
**Risk:** low, about ten lines. The replayed "prompt" is text the model wrote itself; a question resembles its answer less.
**Smallest experiment:** 400 and 2000 tokens of `p2k.txt`, 100 tokens written, 5GB: compare the MB read while writing.

## 2. Usage statistics for each conversation, and refilling in the pauses
**Source:** [MoE-CORE](https://arxiv.org/abs/2610.01950) starts from expert profiles per domain (without them 1.4% slower over long answers); [llama.cpp discussion](https://github.com/ggml-org/llama.cpp/discussions/23324): choosing by a 10-token calibration gave 42% hits instead of 6%.
**Mechanism:** the statistics now carry over from one conversation to the next. Only 27-36% of the uses in one recording fall on the 1803 favourites of the other. Save the statistics with each chat (84KB), load them when it is opened, and read its favourites while the user types (2.3GB, about 1.1 s). A new chat starts from a faint general average.
**Gain [S], MB read up to token 100, code / Japanese:** statistics of the other chat (now) 10,540 / 7,980; those statistics forgotten 7,610 / 5,270; empty cache 7,810 / 5,560; own statistics and refilled 6,330 / 3,700. So **2.7-2.9GB less for a new chat, 4.2-4.3GB less for a reopened one**: at most 1.3-2 s once per switch at 2.1GB/s.
**Risk:** code against Japanese is the extreme case. Refilling must stop as soon as a message arrives. Overlaps with idea 1.
**Note:** the worktree `agent-ad98...` is adding `save_uses()`, one set for the whole program. By these numbers full-strength statistics from another subject are *worse than none*; they should be scaled down or kept per chat.
**Smallest experiment:** a Japanese chat, then a code question, with `uses_` set to zero in between or not (one line): MB read over the first 100 tokens.

## 3. Experts also on a second SSD
**Source:** [SPDK's RAID1 read balancing](https://telematik.prakinf.tu-ilmenau.de/gitlab/pub/spdk/-/commit/a73acd9fa53735c57175ecabd99b7a422dd8eb4a): each read goes to the drive with the least outstanding; two drives gave 1.6 times the reads.
**Mechanism:** `--copy PATH` names a second file with the same experts; `start_load()` picks the drive that would finish first.
**Gain [W]:** two drives of 1GB/s instead of one: about **40 ms per token for code, 20 ms for Japanese**. From 2.1GB/s upwards at most 14-21 / 4-10 ms. Nothing for PCs with one SSD, and none can be shown on this machine.
**Risk:** few users have two SSDs; 14GB more on disk; both files must be checked to be equal.
**Smallest experiment:** on a PC with two SSDs, read random 1.3MB blocks from both at once and compare the sum with the faster one.

## 4. Evicted experts stay until the system needs the memory
**Source:** [`MADV_FREE`](https://man7.org/linux/man-pages/man2/madvise.2.html) (Linux), [`OfferVirtualMemory`](https://learn.microsoft.com/windows/win32/api/memoryapi/nf-memoryapi-offervirtualmemory) (Windows); Chromium [uses the former](https://sources.debian.org/src/chromium/139.0.7258.127-2/base/memory/madv_free_discardable_memory_posix.cc) for data it can rebuild.
**Mechanism:** a second area beyond the budget that the system may empty at any time without swapping. A miss looks there first; if the data is gone, it is read as today.
**Gain [S, W] if 0.5GB survives:** reads -19% / -22%, 6-7 ms per token for code (**about 10%**), 2-4 ms for Japanese (2-4%).
**Risk:** **needs the user's decision**, as it uses more RAM than `--ram`. Linux still counts these pages as used by the program until it takes them (from memory, not checked). An 8GB PC may have nothing to spare. Linux gives no notice: every 4KB page must be touched and checked. Slots do not match 2MB pages, so large pages may be split.
**Smallest experiment:** `--ram 5.5` against `5` shows the gain without code; then see on an 8GB PC how much of 0.5GB survives ten minutes.

## Checked and dropped
| Idea | Result |
|---|---|
| More room for layers that wait more ([MoEpic](https://arxiv.org/html/2509.08342v1), [MLP-aware caching](https://utw10235.utweb.utexas.edu/pub/TR-HPS-2006-003.pdf)) | [S, W] no gain at 2.1GB/s: reads +0.2 to +3%, waiting -2 to +5% |
| Keeping only parts of experts (MoEpic) | [S] in thirds: 3% more reads, no less waiting |
| Finding similar earlier tokens by their first layers ([FineMoE](https://arxiv.org/abs/2502.05370)) | [S] best useful setting: half of the reads right, 5-8% of the misses found |
| Replaying the experts of a repeated passage | code only, 22 cases: 54-59% the same experts, against 48% for any two neighbouring tokens |
| Spare SSD time for the next most useful experts | [S] only 1 in 9 (code) or 1 in 25 (Japanese) is used in the next pass |
| First token runs ahead while others wait | [S] possible in 26-32% of the waits; calculated gain at most 2% |
| Computing rows as they arrive | calculated: about 1%, as only a layer's last expert benefits |
| Grouping experts on disk | reads are already 1.3MB each and contiguous; joining them saves only requests |
| Registered buffers, polling | [measured](https://arxiv.org/html/2512.04859v1) +11 to 32% for many small reads; we make 40-70 large ones per token. An ordinary user may lock only 8MB here, and submission polling takes a core |
| Smaller requests, so that the kernel needs no helper threads (same paper) | does not apply to ext4/XFS: the 6.18 source splits large reads in place, and a running engine showed no such threads |
| Windows IoRing, DirectStorage | IoRing needs Windows 11; the completion port already being written in `agent-a29a...` serves the same purpose. DirectStorage needs an extra DLL (from memory) |
| Heat | tests differ: some drives [slow down after 45 s](https://techpowerup.com/review/team-group-a440-lite-2-tb/8.html) of full-speed reading without a heat sink, others never. We read 0.6-1.4GB/s |

**Ranking:** 1, 2 (first check the warning about `save_uses`), 4 if the user agrees, 3 only for people with a slow SSD and a second one.
