# Handover: a better drafter for Qwen4-35B-A3B without a GPU (role "drafter", 2026-12-26, 09:25)

**Aim:** can a drafter trained for exactly our model (abliterated, 2-bit) be made without a GPU, and what would it bring? Literature, design and costs are done. **The deciding small experiment was not finished: recordings worked, no drafter was scored or trained, so there is no match of our own.** No engine change, no branch, no commit, no patch.

Marks: **[M]** measured by me, **[E]** earlier in this project, **[P]** published by others and not checked by us, **[C]** calculated or simulated. The big model was not run.

## Result so far
1. **The best head from Qwen is already in our file.** Qwen replaced the look-ahead block on 2026-12-07 (trained in several chained steps). Block 40 of `moe.gguf` equals unsloth's copy of that version: 11 float tensors whole, first 1MB of `eh_proj`, `attn_q`, `ffn_down_exps` [M]. Greedy, 13 prompts: 2.45 -> 3.07 tokens per pass for UD-Q2_K_XL [P]. It fits our match not falling with depth (.58 .53 .58 .72 .61 .64 .56, one Japanese prompt [E]).
2. **Tuning the updated head further gave others +4.8%** tokens per pass (3.009 -> 3.152, 4 guesses, 44,711 places [P, Gerombo v6]). With a match higher by .025 our speed rises by about **2.4% on text, 4.3% on code** [C].
3. **The drafter is not the way to 100 tok/s.** With 97% right guesses I get 43 tok/s at 12GB with today's pass (75 ms + 11 ms per further token [E]), 51 with the 75 ms halved [C, `speed.py`; it gives 19.4 tok/s for text today, measured 17.9]. The fixed part of a pass has to shrink.
4. **Recommendation:** train nothing yet. First test the published v6 head (step 1 below): no training, minutes of the big model.

## Published numbers [P]
Chance that guess 1/2/3/4 is right when all before it were:

| Drafter for Qwen4-35B-A3B | Training | Test | By position | Tokens per pass |
|---|---|---|---|---|
| Updated head (ours) | Qwen | Gerombo: ru/en/code, 4 guesses | .754 .729 .732 .750 | 3.01 (chat 2.88, code 2.92, tools 3.65) |
| same, tuned: v4 / v5 / **v6** | v6: about 3,240 own answers at T=0.6 | same | v6 .780 .755 .753 .769 | 3.09 / 3.13 / **3.15** |
| Updated head | Qwen | Japanese, greedy, 26 questions | - | 2.47 (zh 2.55, en 3.11, code 3.64) |
| DFlash2, about 400M numbers, 7 guesses | then 9,600 steps zh/ja/ko | same | .605 .653 .699 .741 -> .638 .657 .741 .730 | 2.82 -> 3.00 (code 6.19 -> 6.30) |
| EAGLE-3, 52MB, 4 bits | not stated | English thinking | .598 .628 .592 | 1.87 (same author's native head: 3.05) |
| EAGLE-3 "veltra", 37MB, 4 bits | not stated | 4 greedy prompts, approximate main model, trees | - | 2.90 |

- Old head, tuned by zjj1993 (2.6M own tokens, dense 52M numbers, 4 chained steps, <1 h on a RTX 3090); chance the main model gives the head's best word at chain step 1-4, T=1, Chinese: .732 .441 .29 .20 -> .728 .637 .569 .517. Training step 1 alone did nothing. wolfiesch also saw step 1 unchanged. The tuned heads of zjj1993, wolfiesch, j2ipper and diffbot all start from the old head: do not use them.
- Other MoE models, EAGLE-3, 7 guesses, 660k prompts, talk/code: GPT-OSS-20B 3.31/3.07 (T=0), 3.12/2.89 (T=1); GPT-OSS-120B 2.81/2.47, 2.53/2.27; Qwen3-235B-A22B 3.33/4.65, 2.96/4.09. DeepSeek-V3's own head at T=1 2.82/3.17, tuned 3.88/4.64. Qwen3-Next-80B-A3B head (5,000 samples, GSM8K) .897/.719/.476 -> .912/.776/.616, cumulative.
- Tenfold data: +0.08 tokens per pass; tenfold drafter size: +0.74 (scaling-law paper).
- Pattern: the first guess gains 0-3 points; chained training lifts the later ones, which the updated head already has. For Japanese at T=1 no lossless one-token method can pass .446 on our sample; we have .431 [E].

## Designs for this engine
| | A: tuned look-ahead block | B: small EAGLE-3 network |
|---|---|---|
| Input | 8192 numbers after the last layer + token, as now | states after 3 layers + token |
| Size | same tensors, +0MB | about 37MB at 4 bits with 32k words of its own, +4MB attention window |
| Time per guess | 4.3 ms [E] | about 1 ms at 37GB/s [C] |
| Work | requantise block 40, no engine code | new layer, recording, reader |
| To equal today | - | match .52 on text (now .58), .72 on code (now .776) [C] |
| Gain | +2.4% / +4.3% (match +.025) | +7% / +10% **only at equal match**; the 52MB one above is far below the head |

Reads per guess today [C from tensor sizes]: dense 33MB, 8 experts 14MB, 65,536 output words by their top 2 bits about 42MB, i.e. 2.4 ms of the 4.3 ms. **Side finding, untested:** bringing a guess from 4.3 to 2.5 ms gives +3.6% / +5.2% [C], as much as the tuning, without training. DFlash2 stays rejected.

## Cost of making A or B on 4 vCPUs [C]
16KB per token (8KB in 8 bits): 1M tokens = 8-16GB, so record and train in portions. Own answers at 15-20 tok/s: 14-19 h per 1M; given text at 100 tok/s: 2.8 h. Training about 5 h per epoch of 1M tokens at an assumed 100 GFLOP/s. The 2.6M-token recipe: about 45 h recording + 35 h training; recording divides over machines, training does not. Kaggle (free, about 30 GPU hours a week) would do for training but needs an account of the user and an upload of some 20GB.

## Experiment: state (`handover/drafter/`)
Qwen3-0.6B with a published EAGLE-3 drafter; question: what do 14k-30k own tokens bring for Japanese, English and code, against output-only correction, training from scratch and copying?
- **Works:** `rec.cpp` + `transformer_rec.diff` (16 answers side by side, each with its own stretch of attention memory; about 80-130 tok/s, 1.30GB); texts read sensibly. Recorded: 7,462 test and 14,571 training tokens. Deleted because of their size; remade in about 4 minutes of running time.
- **Never run:** `dr.py`, `train.py`, `first.py` (only checked for syntax). `first.py` scores the published drafter; a very low match there means my reconstruction of its forward pass (order of inputs, shift) is wrong, not that the drafter is bad. The copying baseline is not written.
- **To run:** copy the folder to `$S/drafter/src`, the `.ids/.kind` files to `$S/drafter/rec`, `sed -i "s#@S@#$S#g" *`, apply the diff to a copy of `engine/src/transformer.cpp` named `transformer_rec.cpp`, create `src/done/`, load `model.safetensors` of the drafter as `rec/head.safetensors` (112MB, `first.py` deletes it), Python with torch and numpy, `Qwen3-0.6B-Q8_0` as .mkp and .gguf, engine built (`libmk.a`). Then `lock.sh shared ./more.sh` until `done/` holds every line of `steps.txt`; each call does the next open steps. `rec.cpp` sets ram 1.45GB itself; the newer rule for this model is 2GB.

## Next steps
1. **Decides A, no training:** read about 6,000 of the model's own tokens (`ad/gen_ids.txt`), store the 8192-wide states (50MB in 8 bits), score today's block and v6 on them offline with chains of 4, Japanese and code apart. v6 is `model-mtp-bf16.safetensors`, 1.72GB, same tensor names and shapes as Qwen's; I compared samples: dense parts changed by 0.2-7%, experts by 1-2% [M], so the whole block must be swapped. Its training had no Japanese that I could find and another abliterated base: Japanese may gain nothing. Below +2 points: stop here.
2. If it gains: requantise v6 to the types of block 40, write it into a copy of the model, compare speed; output must stay identical.
3. Time a guess part by part (point "side finding").
4. The small experiment only if B is still wanted.

## What did not work
Masking the other conversations in one shared attention memory (12 tok/s instead of 80). Many requests to the Hugging Face API in a row: rate limit; pause between them.

## Sources
Hugging Face: Gerombo/Qwen4-35B-A3B-Unbound-MTPv6-BF16 and -R395-GGUF (`benchmarks/audit-qwen4-v6-k4.json`), zjj1993/Qwen4-35B-A3B-MTP-ChainTuned, wolfiesch/Qwen4-35B-A3B-mtp-tuned-GGUF, j2ipper/Qwen4-35B-A3B-MTP-draft-head, diffbot/Qwen4-35B-A3B, shinmegamiboson/Qwen4-35B-A3B-LookAtMyQuant-drafter, mrretslav/veltra-qwen4-35b-a3b-eagle3-v5, GavinLucky/SGLang-EAGLE3-Qwen3-0.6B-SpecForge (MIT). GitHub: Anionex/qwen4-dflash2-cjk (`evidence/summary`), zengjiajun0623/qwen4-mtp-chaintune (training code). arXiv: 2602.23881 (LK losses), 2509.18362 (FastMTP), 2505.07858 (scaling laws), 2408.15766 (HASS), 2611.14399 (REAL). Gerombo v6 is Apache-2.0; check the licence of any other file before use.
