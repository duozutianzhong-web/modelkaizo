# models-a: LLM families of Western makers - handover

**State: nothing committed, no code written, nothing compiled or tested** (the build never got a slot in lock.sh), hence no patch. This is the ranking, what
reading llama.cpp's source showed, and a design. Facts come from the source unless marked otherwise.

## A defect in what README already promises (do this first)
Real Mistral 3 files probably do not run. The header of Devstral-Small-2-24B has `mistral3.attention.temperature_scale` = 0.1, and the last check in `Transformer::Transformer` throws for any
value but 0 (seen in the code, not run). Ministral 3 is probably the same (its header was not read). Fix: multiply the queries of every layer by `1 + scale * ln(1 + floor(pos / original_context_length))`, pos from 0. A tiny model
that shows it needs `original_context_length` below the prompt length (150), e.g. 32. Such a file has yarn too (factor 48, log multiplier 1).

## Families by use
Hugging Face GGUF downloads: top 1000 repositories, Dec 2026 ("~": from a search by name, so less certain).
| family | downloads | what it needs beyond transformer.cpp |
|---|---|---|
| **gemma4** (E2B/E4B, 26B-A4B, 31B) | 45M | see below; much |
| **inkling2_loop** (Inkling-2-Mini 26B), inkling2 | 21M | short convolutions, relative positions, attention over depth, looped layers: a file of its own |
| **muse-glimmer** (Meta, 30B) | 13.8M | small: output gate, norm on the embeddings |
| **lfm2moe, lfm2, lfm3** | 4.5M, 4.1M, 3.5M | short convolution layers; lfm3 also a gate per head and rope factors |
| nemochonk (95B-A7B) | 7.2M | not in this llama.cpp copy, so no reference values |
| **gpt-oss** | 3.5M | attention sinks, biases of the experts, its activation, softmax after the choice |
| k2-horizon | 1.9M | output gate, norm in groups, a mixture of experts for the values |
| **nemotron_h_moe, nemotron_h** | 1.8M, ~0.3M | Mamba-2; layers that are only one of SSM, attention, feed-forward; ungated relu^2 |
| flint, laguna (Poolside) | 0.42M, 0.18M | flint: sinks + rope pattern; laguna: softplus gate, heads per layer, two ropes |
| granitehybrid | ~0.3M | Mamba-2 |
| gemma3n | ~0.24M | file not read; per-layer embeddings, "altup", "laurel" |
| mistral4, llama4 | 0.21M, 0.17M | see below |
| falcon-h1, command-r, starcoder2, falcon, cohere2, phimoe | ~0.13M, ~0.12M, ~0.09M, ~0.04M, ~0.04M, ~0.02M | LayerNorm, attention and feed-forward side by side, feed-forward without gate |
Already covered by a supported name: Granite 4.2 (`granite`; read from its header), Phi-4 mini (`phi3`), OLMo 3 (`olmo2`). Not verified with real files.

## Facts
- Rope, adjacent pairs (`pairs`): muse-glimmer, llama4, mistral4, cohere2, command-r, granitehybrid. Halves: gemma4, gemma3n, gpt-oss, lfm*, laguna, flint, k2-horizon, falcon, falcon-h1,
  starcoder2, phimoe, nemotron. None: nemotron_h*, inkling2.
- **gemma4**: window pattern array; `key_length_swa` differs from `key_length`, so head size and rope dimensions are per layer; `rope.freq_base_swa`; rope factors (`rope_freqs`) only in full layers.
  Attention scale 1. Values are RMS-normed without weights; `attn_v` may be missing (= k). Last `attention.shared_kv_layers` layers have no k/v: they look at the last layer of the same type
  that has them (n_kv-2 for window layers, n_kv-1 for full ones). `layer_output_scale` multiplies the residual at the end of a layer. Tied embeddings, scaled by sqrt(D).
  Per-layer embeddings (E2B/E4B): `per_layer_token_embd` row [layers][p] * sqrt(p/2) + rms_norm(per_layer_model_proj * x0, eps * D) * proj_norm / sqrt(2); after the feed-forward part
  res += post_norm(proj * (gelu(inp_gate * res) * row[l])). pack.cpp leaves this table in the GGUF as Qwen4's "n-gram" file; for gemma4 copy it into the pack.
  MoE: dense branch (ffn_norm, post_norm_1) + experts (pre_norm_2, post_norm_2), sum -> ffn_post_norm. GELU. The router sees rms_norm(res) * gate_inp.scale / sqrt(D), not the experts'
  input. Optional factor per expert `ffn_down_exps.scale`.
- `ffn_gate_up_exps` (gate rows first, then up) occurs in gemma4 and inkling2: split it when packing. pack.cpp also skips every name with `_exps.`, so biases and scales get lost.
- **gpt-oss**: `attn_output.bias`, `attn_sinks` (one logit per head that takes part in the softmax, value 0), router bias, biases on all three expert matrices. Choice by raw logits, weights = softmax
  over the chosen ones. Activation: x = min(gate, 7), y = clamp(up, -7, 7): x * sigmoid(1.702 x) * (y + 1). Window every 2nd layer. Second norm is `post_attention_norm`.
- **muse-glimmer**: RMS norm without weights on the embeddings; gate sigmoid(attn_gate * attention input) per element before attn_output; eps 1e-8 for the two post norms; `logit_scale` multiplies
  (granite divides; cohere2 multiplies too); final soft cap; pattern 4, only window layers rotate (same in cohere2).
- **lfm2/3** convolution layers (`head_count_kv` = 0): in_proj -> b, c, x; causal depthwise convolution of b*x over `shortconv.l_cache` tokens; out_proj(c * conv). lfm2 calls the last norm `token_embd_norm`.
- **nemotron_h**: SSM if head_count_kv and feed_forward_length are both 0, attention if only the latter is. Sigmoid routing with bias; optional latent projection around the experts (the router and shared expert see the full
  vector). Expert sizes and counts may vary by layer.
- **llama4**: chunked window (a token sees back to the start of its 8192 block), every 4th layer full and without rope but with temperature (0.1, floor 8192, pos + 1); rope layers RMS-norm q/k after rope, without
  weights, except with 128 experts; experts chosen by logits, weighted by sigmoid **before** the feed-forward part. **mistral4** runs DeepSeek-V2's graph in llama.cpp (temperature as above).
- **laguna**: yarn only in full layers, `rope.dimension_count_swa`, softplus gate per head or per element. **flint**: `rope_pattern` array, qk norm, sinks. **k2-horizon**: gate log2(1 + 2^x), qk-norm weights per head, V = sum w * silu(W_k x).

## Design I was about to build (common code stays common)
- `Layer` gets its own heads, head size, `from` (whose k/v it looks at), `og` (gate) and kind of mixer (attention, convolution, SSM, none). Two `Rope{dims, mag, freq, angles}` instead of `freq_/freq_local_`.
- A vector of ones as weight gives every norm without weights; LayerNorm = subtract the mean, then `rms_norm`, then the bias. Sinks: one more column in the softmax row of `look()` (row stride + 8).
- `MoeRule`: activation, choice by logits, biases, factor per expert, separate router input. Ungated experts: store `up` as part 0 and leave part 1 empty (weight_store tests part 0 for "has experts").
- Convolution history as float32 in a ring by position (undo is then free, half floats would lose precision), saved in the state file, not per token. Mamba-2 needs snapshots for undo:
  search_need.cpp calls `accept(s, 0)`. The state undo in models-b.patch serves the same purpose; share it. models-b also needs the gate (spark2_5, step35), heads per layer and sinks (mimo2).

## Reference values
llama.cpp f5e6915c2 as vendored by llama-cpp-python 0.3.38: `$S/lcpp/src/vendor/llama.cpp` (built; one file per family in src/models). `models-a-refrun2.cpp` (next to this file; binary `$S/refrun2 model.gguf ids.txt n_gen
out.bin threads`) writes the logits of every prompt position and prints greedy ids; `models-a-compare.sh ARCH...` makes a tiny model, runs both programs and prints the largest difference (adjust its paths; it uses `$S/tiny/mk.py`, the
repository has `engine/tests/tiny/make_tiny.py`). Prompt: 150 ids, `random.seed(3); randrange(300)`. The ids go into `expected.json`. Choose window and original context below 150, or they are not tested.
Ranking: `https://huggingface.co/api/models?filter=gguf&sort=downloads&direction=-1&limit=1000&expand[]=gguf&expand[]=downloads`, summed by `gguf.architecture`.

## Next steps
1. Mistral 3 temperature. 2. muse-glimmer (much use for little work: gate, norm without weights). 3. gemma4 dense, then E2B/E4B, then 26B-A4B. 4. gpt-oss, flint. 5. lfm2, lfm2moe, lfm3. 6. inkling2_loop.
7. Mamba-2: nemotron_h*, granitehybrid. 8. llama4, mistral4, laguna, k2-horizon, cohere2 and the rest. Tokenizer rules and chat layouts of the new families were not checked (`gemma4`, `llama4`, `gpt-4o`, `lfm2` rules exist).
