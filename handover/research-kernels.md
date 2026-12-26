# Faster multiplication of 2- to 4-bit weights with one or two vectors

Commit 9709eb5. **Every gain is an estimate from counting instructions (uops); nothing was built or timed.** All ideas keep the integer sums, so the output bits stay the same. M = number of input vectors; p5 = the only Intel port for 512-bit permutes.

At about 47 GB/s this machine delivers 123 G weights/s of D3 (N4 87, K5 67, B8 44), times M. The AVX-512 kernel reaches 137 (M=1) and 220 (M=2) for IQ3_XXS with 4 threads. So at M=1 from RAM, memory is the limit there; AVX2 is limited by computation.

| Rank | Idea | For | Kernel alone, M=1 / M=2 |
|---|---|---|---|
| 1 | Unsigned weights in the AVX2 `n4` | experts on PCs without AVX-512 | IQ3_XXS 1.5x / 1.5x, IQ3_S 2x / 2x |
| 2 | Renumbered codebooks | IQ3 with AVX-512 | D3 1.21x / 1.10x, Y3 1.37x / 1.37x |
| 3 | Layouts as small as the source | Q4_K, Q4_0 and others; not the main model | up to 1.2x to 1.9x where memory is the limit |
| 4 | Shares by core speed | CPUs with fast and slow cores | 5-15% there, 0 here |
| 5 | AMX for reading | Xeon, M >= 8 | about 2x for M=16, nothing for M=1-2 |

## 1. Unsigned weights in the AVX2 `n4<1|2>`
`n4` still pays abs + sign. The AVX-512 kernel and the AVX2 path for many inputs already add a constant and correct with the input sums; do the same here, and add in 16 bits for longer.
- **IQ3_XXS**: all table values are even. Table = value/2 + 31 (0..62). `and, srl, and, 2 shufb`, then per input `2 maddubs, add16, madd, add32`; at the end subtract 31 x input sum and double. Largest 16-bit sum 31,496 (checked).
- **IQ3_S**: value = 2c' - 15 with c' = c>=8 ? c : 7-c (checked for all 16 codes). If `expand()` writes c' (in RAM only, a new table id), no table lookup is left: `and, srl, and, 2 maddubs`, one `madd` per 32 inputs. Largest sum of 16 products 30,480 (checked).
- **AVX-VNNI**: +constant for every table, also IQ4 (+128). Without VNNI, IQ4 has to stay as it is (range 240).
- **Uops per 64 weights, now -> then**: XXS 15 -> 10 (M=1), 23 -> 15 (M=2); IQ3_S 15 -> 7.25, 23 -> 11.5; VNNI 11 -> 7, 15 -> 9.
- **Gain**: AVX2 see table; VNNI 1.6x / 1.7x; AVX-512 none (has it already).
- **Risks**: worth little if helper "compact" shows that experts should stay compact in RAM on AVX2, because then `book3` runs instead of `n4`. The 16 layers whose down matrix is IQ4 gain only in gate and up without VNNI.
- **Smallest experiment**: XXS only, about 10 lines; kernel benchmark with MK_ISA=avx2 and avxvnni, M=1,2, then test_kernels.
- **Sources**: same principle in [bitnet.cpp](https://arxiv.org/html/2502.11880v1) (I2_S, maddubs) and the [AVX2 kernels for AI PCs](https://arxiv.org/html/2508.06753v1).

## 2. Renumbered codebooks (AVX-512 VBMI; X3, D3, Y3)
`book3` looks up both halves of an entry in the whole table: 2 x 4 `vpermb` (256 entries) or 2 x 8 (512). The numbering of the entries is free. I searched for one where **weights 0 and 1 come from a single 64-byte table**, and found it for both codebooks:
```
A = T0[n]                        // 4 or 8 vpermb, as now: levels of weights 2, 3 + repair bits 3 and 7
B = vpermb(n, T1) ^ (A & 0x88)   // 1 vpermb (uses the low 6 bits of n by itself) + 1 vpternlog
w2 = vpermb(A, VA), w3 = vpermb(A >> 4, VA), w0 = vpermb(B, VB), w1 = vpermb(B >> 4, VB)
w = mask_sub(w, negative, 124, w)   // replaces the masked add of 8; vpermb ignores bits 6-7, VA and VB repeat over the rest
```
- **Checked** in Python with the engine's own tables: every entry x 16 sign patterns x neighbouring bits of the 16-bit shift, 16,384 + 32,768 cases, none wrong. Tables ready to include: `research-kernels/relabel_tables.h`; test: `check.py`; generator: `quarter.py` (needs numpy, highspy).
- **Uops per 256 weights, now -> then**: D3 26+4M -> 23+4M, of these on p5 17 -> 14. Y3 39+4M -> 30+4M, on p5 26 -> 19.
- **Gain**: D3 17 -> 14 cycles (M=1), 17 -> 15.5 (M=2); Y3 26 -> 19 for both; an expert D3+D3+Y3 1.28x / 1.2x. AVX2: none, it loads entries from memory.
- **Cost**: codes must be renumbered. In `pack` this changes the file format, so users would have to convert again; after loading it is one pass over the codes (my guess: 50-150 us per expert, against about 600 us of reading), and AVX-512 needs the RAW step that AVX2 has. `book3_code`, the scalar kernel and the AVX2 tables must use the same numbering. **Risk**: from RAM the gain may vanish at M=1.
- **AMD Zen 4/5, separately**: `vpermi2b` is one uop there (three on Intel) and halves the T0 lookups. Cannot be measured here.
- **Smallest experiment**: replace `Book::weights` in a benchmark, renumber random codes, compare sums and time for M=1,2, once from L2 and once from RAM. Start with Y3.
- **Sources**: [llama.cpp PR 33331](https://github.com/ggml-org/llama.cpp/pull/33331) (IQ3 grids in registers; about 24 G weights/s per core on an i5-11400H, this engine about 34 here), [Quicker ADC](https://arxiv.org/pdf/1812.09162) (split tables with VBMI), [uops.info VPERMB](https://uops.info/html-instr/VPERMB_ZMM_ZMM_ZMM.html), [VPERMI2B](https://uops.info/html-instr/VPERMI2B_ZMM_ZMM_ZMM.html). I found no source for the renumbering itself.

## 3. Layouts as small as the source for common block formats
`choose_format` widens some formats: Q4_K to K5 (5.63 bits, one bit plane is always zero; 4.63 would do), Q4_0 and IQ4_NL to B8 (8.5 instead of about 4.5), Q3_K to K6 (6.56 instead of 3.44), IQ2_XXS and IQ2_S to S4 (4.56 instead of 2.06 and 2.56).
- **K4**: `v & 0x0F`, `(v >> 4) & 0x0F`, 2 `vpdpbusd` per input; or `v & 0xF0` with its own sum, shifted right by 4 once at the end.
- **Unpacking per 128 weights (AVX-512)**: 9 -> 3 uops. AVX2 can add 8 products in 16 bits.
- **Gain where memory is the limit**: Q4_K 1.22x, Q4_0 up to 1.89x and half the RAM.
- **Risks**: a new layout for every kernel set, and models must be packed again.
- **Smallest experiment**: K4 only; `small/qwen2.5-0.5b-instruct-q4_k_m.mkp`, tokens/s before and after.
- **Source**: [llama.cpp PR 29397](https://github.com/ggml-org/llama.cpp/pull/29397) (Q4_K with VNNI and VBMI; faster reading, generation unchanged).

## 4. Shares by core speed on hybrid CPUs
`spread` gives equal ranges and lets idle threads steal. Instead keep a smoothed speed per thread from measured times (the paper's filter factor is 0.3) and size the first ranges by it.
- **Uops per weight** unchanged. **Gain**: [the paper](https://arxiv.org/html/2411.19542v1) reports +19% bandwidth for matrix x vector on an Ultra 125H, but against a split without stealing; my guess here is 5-15%, on AVX2 (such CPUs have no AVX-512).
- **Risk**: noise on busy machines. **Smallest experiment**: slow one CPU with a pinned busy process, compare time per layer.

## 5. AMX, only for reading
The 64-byte vectors (16 rows x 4 inputs) already have the shape of an AMX weight tile. Unpack to L1, `tileloadd`, `tdpbusd` with 16 inputs, `tilestored`.
- **Uops**: one [`tdpbusd`](https://uops.info/html-instr/TDPBUSD_TMM_TMM_TMM.html) (16 cycles) replaces 256 `vpdpbusd`; unpacking stays. **Gain**: about 2x of the matrix part for M=16; AVX2 none.
- **Small M**: [KTransformers](https://github.com/kvcache-ai/ktransformers/blob/main/doc/en/AMX.md) switches to AVX-512 at 4 tokens per expert or fewer; [SparAMX](https://arxiv.org/html/2502.12444v1) sees no advantage at batch size 1.
- **Risk**: not in PCs with 8GB, so the target users gain nothing. **Smallest experiment**: one D3 matrix, M=16, from L2.

## Looked at and not recommended
- **[T-MAC](https://arxiv.org/pdf/2407.00088)**: its fast 8-bit sums are not exact. On x86 the bitnet.cpp paper measures plain `maddubs` as fast as exact tables (35.0 and 35.4 tokens/s on an i7-13700H; T-MAC 18.1).
- **[Vec-LUT](https://arxiv.org/html/2512.06443v2)** pays only from about 8 tokens; **[FairyFuse](https://arxiv.org/html/2604.20913)** is for weights -1, 0, 1.
- **GFNI** for the signs: same number of uops. **AVX-VNNI-INT8** (signed x signed) only saves what idea 1 saves already.
- **Halving both tables in idea 2**: no numbering found; a solver excluded nearly all variants tried, and it would save only one more permute per 256 weights.
