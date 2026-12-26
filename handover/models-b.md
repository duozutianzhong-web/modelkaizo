# models-b: LLM families of Asian makers - handover

**State: nothing committed, nothing compiled, nothing tested.** The build never got a slot in lock.sh. `models-b.patch` (against
claude/gifted-cerf-1ux70l = c6ecc7b) is a first draft; everything below about architectures comes from reading llama.cpp's source, not from runs.

## The patch
1. `delta_net.{h,cpp}`: the gated delta net (Qwen4) and its per-channel variant KDA (GLM5) moved out of `Qwen4::linear` / `Glm5::linear` into
   `Model::delta_net()` with `DeltaRule`, `DeltaLayer`, `DeltaInput`, `DeltaState` (settle/save/load). Must stay bit-identical for both models: check
   greedy ids/logits before/after, and speed for one token and for prompts (key/query rows are now shared scratch, the rest is per thread, for both).
   Qwen4's saved-state format is meant to be unchanged; GLM5's changed order, so its magic number was raised (old GLM5 conversations are refused).
2. `transformer.*`: layers may be delta nets (`slot >= 0`, `linear()`), queries with a gate per channel (`paired`); state undo (at most kUndo of a pass
   of at most kChunk) and save/load. New kinds `qwen35`, `qwen35moe`, `qwen3next`. `Layer::og` (per-head gate `attn_gate`) is loaded but **not applied yet**.
3. `make_tiny.py`: cases for the three. `expected.json` and README are not updated.
Commit 1 alone first (it touches qwen4.cpp, which speed helpers edit), then 2 + 3.

## Families by use (Hugging Face GGUF downloads, top 1500 repositories, Dec 2026)
| family | downloads | state here |
|---|---|---|
| qwen4exp, qwen3, qwen2, qwen3moe, hunyuan-dense, glm5-next, glm4moe, deepseek2 (also Kimi K2, GLM-4.7-Flash), glm4 | 171M, 15.6M, 8.5M, 4.3M, 3.2M, 2.4M, 1.6M, 1.4M, 0.2M | in README |
| **qwen35** (Qwen3.5/3.8 dense), **qwen35moe** (3.5/3.6 MoE), **qwen3next** | 127M, 31M, 2.2M | draft in patch |
| **qwen3vl**, **qwen2vl**, **qwen3vlmoe** (text part) | 10.6M, 3.8M, 0.8M | probably only a line in `kKinds` (same as qwen3, qwen2, qwen3moe) |
| **deepseek41**, **deepseek4** | 7.3M, 2.8M | large, not started; deepseek4.cpp unread |
| **spark2_5** (iFlytek, 4B) | 4.4M | small: apply `og`, per-layer heads |
| **bailingmoe3** (Ling-3.0) | 1.4M | KDA + MLA |
| hy_v4_flash / hyv4, minicpm5_moe | 1.1M, 0.6M | names not found in this llama.cpp copy, so no reference (it has `hy_v4`) |
| glm-dsa, kimi-k3, step35, nanbeige, minimax-m2 | 0.5M, 0.3M, 0.3M, 0.3M, 0.2M | not started |
| below the top 1500: bailingmoe, bailingmoe2, dots1, hy_v3, hunyuan-moe, ernie4_5-moe, mimo2, kimi-linear, deepseek32, exaone4, exaone-moe, plamo2/3, minicpm(3), minimax-m3 | small | not started |
Not checked yet: Japanese models (LLM-jp, PLaMo, Sarashina, Rakuten, Swallow), neither architecture nor tokenizer.

## Facts
- Rope pairs adjacent (`pairs`): bailingmoe, bailingmoe3, ernie4_5-moe, deepseek32/4/41, glm-dsa, hy_v4, nanbeige, minicpm. Halves: the qwen ones, bailingmoe2, dots1,
  hunyuan-moe, hy_v3, minimax-m2, mimo2, step35, spark2_5, exaone*, plamo*, minicpm3. None: kimi-linear, kimi-k3.
- qwen35*/qwen3next: delta net unless (layer+1) % `full_attention_interval` (4) == 0, or by `attention.recurrent_layers`. Second norm is `post_attention_norm`. Output gate silu
  (Qwen4: sigmoid); eps of the q/k norms is the layer norm eps. qwen3next: key head = value head / ratio (others: modulo), `ssm_ba` interleaved per key head, old files have `ssm_in`.
- Expert weights normalised: minimax-m2, hunyuan-moe, ernie4_5-moe always; bailingmoe, bailingmoe2, dots1, hy_v3, step35 by `expert_weights_norm`, default no. Gating softmax for
  hunyuan-moe, ernie4_5-moe, bailingmoe; default sigmoid for hy_v3, step35; else by key. hy_v3's bias may be named `exp_probs_b` without `.bias`.
- hunyuan-moe: q/k norm after rope (`norm_last`). minimax-m2: norms over all heads, rope on 64 of 128 dimensions.
- spark2_5: GELU, window pattern array, `rope.freq_base_swa`, heads per layer, `attn_gate` = one sigmoid per head.
- step35: the same gate (optional), heads per layer, full-attention layers rotate half the dimensions, rope factors only there, separate activation limits for experts and shared expert
  (`swiglu_clamp_exp/shexp`; `MoeRule` has one). mimo2: attention sinks, as in gpt-oss (models-a's topic; share it).
- nanbeige: all layers run `num_loops` times, each with its own memory, output norm in between unless `skip_loop_final_norm`.
- bailingmoe3/kimi-linear: KDA where `head_count_kv` is 0; bailingmoe3 has only `ssm_f_a`/`ssm_g_a`, kimi-linear also `_b`; `linear()` in the patch expects that but builds
  the rule from `ssm.group_count` only.
- `ffn_gate_up_exps` (gate and up in one tensor) is an option of the converter; pack.cpp does not read it. Check whether popular files use it.
- `QMat::nr` is padded to 16 rows: leave that much room behind every product.
- Tokenizer rules missing: kimi-k2 (custom), spark2_5, bailingmoe/bailingmoe2/llada-moe (like qwen2 but `\s*[\r\n]` takes one line break), minimax-m2 (= gpt-4o), hy_v4 (= deepseek-v3), exaone-moe,
  seed-coder, deepseek-llm, deepseek-coder, tokenizer model plamo2.

## Reference values
llama.cpp copy: `$S/lcpp/src/vendor/llama.cpp` (built). `$S/refrun2 model.gguf ids.txt n_gen out.bin [threads]` writes the logits of every prompt position and prints `gen:` ids;
`$S/refdump.cpp` dumps intermediate tensors. Prompt: 150 ids, `random.seed(3); randrange(300)`. Greedy ids go into engine/tests/tiny/expected.json.
`$S/models-b/cmp.sh ARCH...` makes the tiny model, runs both and prints the largest logit difference (it expects the program in `$S/models-b/build`; adjust E and T).
`$S/models-b/v.sh NAME`, `g.sh NAME`: condensed llama.cpp source of an architecture (they hide some norm lines; check the original).

## Next steps
1. Apply the patch, compile, `cmp.sh qwen35 qwen35moe qwen3next`, run.py and selftest on every instruction set; Qwen4 and GLM5 before/after.
2. qwen3vl, qwen2vl, qwen3vlmoe; then `og` + heads per layer: spark2_5; then bailingmoe3 (+ kimi-linear); then the cheap MoE ones above.
3. Tokenizer rules against llama.cpp ($S/tokcmp.py, tokfuzz.py show how); Japanese models. 4. deepseek32/glm-dsa, then deepseek4/41.
