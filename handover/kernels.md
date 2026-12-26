# Hand-over: compute of experts for 1-3 tokens (helper "kernels")

State: one unfinished change in kernels.patch, nothing committed. **I have not one timing of my own**: all of them were still waiting for the lock. What follows is counted, looked up, or taken from older files, and says which.

## What is in the way (check this first)
Sizes from the model file (`dir.cpp`):
- An expert: gate and up D3 512x2048, down Y3 2048x512 (1.253 MB; layers 0-15, 24-31) or N4 (1.368 MB; layers 16-23, 32-39). Look-ahead layer: K5, 2.21 MB.
- 8 experts x 40 layers = 416 MB per token if no two tokens share one: 8.8 ms at 47 GB/s (README's figure). Shared experts and routers: 134 MB per pass, 2.8 ms.
- All matrices outside the experts: 2.13 GB per pass, about 45 ms at 47 GB/s. **They, not the experts, are the largest part of a written token.** Largest: attn_qkv_gate 531 MB, output 417, ssm_out 267, hc_* about 380, attn_q 190.

Older run ($S/m1.out, 25 Dec, 1 token per step, older version, shared machine): moe 31.8 ms/token, of which 7.3 waiting for SSD. The remaining 24.5 ms are about twice the 11.6 ms that bandwidth asks for. Where the other half goes is not known; finding out is worth more than any faster kernel.

Compute against memory, one input, 4 threads, 2.75 GHz: 47 GB/s are 4.3 bytes per cycle and thread, i.e. 23 cycles per 256 weights of D3 and 26 of Y3. Compute of the current kernel, counted from port 5 alone, is at least 17 and 26. So both limits are close together at 1 input; a faster kernel can only help where they do not overlap perfectly, at 2-3 inputs, or with fewer threads. This is an estimate, not a measurement.

## The patch (AVX-512, formats X3, D3, Y3)
**Compiled without warnings, never run**: neither test_kernels nor a speed or bit comparison has been done, unless check.txt next to this file says otherwise. It needs GFNI, which it adds to the CPU check in kernels.cpp and the flags in CMakeLists.txt; a CPU or virtual machine without GFNI would fall back to AVX2.
Idea: permutations have only port 5 (vpermb, vpshufb zmm, kmovq to a mask, vptestmb zmm, broadcast from a general register), so move the rest elsewhere:
- signs: one vpermb + one vgf2p8affineqb (as a bit transposition, port 0) + vpternlog instead of four kmovq + four masked additions;
- Y3: its magnitudes are 1,3..15, so weight + 15 is linear in the bits of level and sign: vgf2p8affineqb instead of vpshufb. The shift becomes 15 instead of 62; integer sums, hence results, should stay the same bits;
- X3/D3: vpermb with a table of 64 ignores the two upper bits, so no masking is needed. (62 instead of 60 as the last magnitude makes the affine trick impossible here);
- merging masked vpermb instead of blends; the first value of the sums is computed once per call and broadcast from memory; tables are loaded once per call, not per group.
Counted cycles per 256 weights at 1 input: D3 17 -> about 14, Y3 26 -> about 18.5.
Risk: signs3() stores a D3 plane word next to a 24-byte copy and book.weights() loads 32 bytes over both. They are written a superblock ahead so that store forwarding does not stall; check it.

## Looked up (uops.info, uops.txt here; Sapphire Rapids is not listed, values are Ice Lake / Alder Lake-P)
vpermb zmm p5, latency 3; vpermi2b zmm 2p5+p05 (no better than two vpermb); vpshufb zmm p5, ymm p15; vgf2p8affineqb zmm p0, latency 3; vpdpbusd zmm p0 (a server core has a second unit on p5: assumed, not verified), latency 5; vpternlog, masked vpaddb/vpsubb, vpblendmb zmm p05; vpmovb2m p0; zmm shifts p0; vpsignb, vpabsb, vpmaddubsw, vpmaddwd ymm p01. Zen 4: 512-bit vpermb and affine one per cycle.
AMX: by reasoning only: a tile product takes about 16 cycles whatever the number of inputs and the weights must be unpacked to memory first, so I expect no gain below 4 inputs.

## Next steps
1. `check.sh`: test_kernels with the new kernels, then the same hashes from kb_old and kb_new (paths inside point to my folder and worktree; adapt them).
2. `bw`: read bandwidth by threads, pages and prefetch distance. Then `moe`: Model::moe on experts that are all in RAM, 1-3 tokens; compare with bytes / bandwidth. The file it needs is made by `mkpack` (sparse: 678 MB nominal, 2 MB on disk, zero weights, random routers).
3. If moe is well above bytes / bandwidth, look at layers.cpp (not in my list of files): the first group of every share of rows and of every expert is not fetched ahead (12.5 KB); Products::some() hands out 8 groups at a time to helpers; jobs[j + 1] is known early, so its first groups can be fetched into L2 while `down` of the current expert is computed.
4. AVX2 / AVX-VNNI: n4() for 1-2 inputs uses vpabsb + vpsignb per product. The unsigned weights that several() already uses for 3 and more inputs avoid both (counted: 15 -> 10 instructions per 64 weights on AVX2, 11 -> 7 on VNNI). Not written.
5. N4/S4 on AVX-512: vpermb with a repeated table instead of vpand + vpshufb, 14 -> 10 instructions per 256 weights. Not written; probably hidden by memory.
6. Fewer lookups by renumbering the 256 codebook entries, so that quarters of the table can share a lookup (8 -> 6, perhaps 4 per 64 entries). Needs a changed layout or a pass over each expert after reading it; feasibility not checked.

## Commands
`kb THREADS MB REPS [FORMATS]` prints G weights/s, cycles per 256 weights and a hash of the results for 1-4 inputs (small MB: in cache; 600: from memory). `moe FILE SECONDS [THREADS]`. Build: `g++ -std=c++20 -O2 -I engine/src X.cpp build/libmk.a -lpthread`. MK_ISA=avx2|avxvnni|avx512.
