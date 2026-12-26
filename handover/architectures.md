# Architectures the engine does not have yet, by downloads (helper "coverage", 2026-12-26)
From GGUF headers and listings of about 2,600 Hugging Face repositories. Downloads are Hugging Face's own numbers, summed over the repositories looked at: order, not totals. Specials are read from llama.cpp's graphs and from headers; nothing was run.

In work elsewhere: qwen35 (154 repos, 119.3M), qwen35moe (51, 28.4M), qwen3next (12, 1.7M); done: gemma4 (102, 45.1M), muse-glimmer (27, 13.8M).

## Over 1M
1. inkling2_loop (27, 21.4M; unsloth/Inkling-2-Mini-GGUF): no RoPE but learned relative position bias, sink logit per query, clipping of q/k/r, causal short convolutions on k, v and both outputs, sigmoid output gate, residuals attending over earlier blocks, MoE in every layer (joined ffn_gate_up_exps, SiTU). Core layers run n_passes times with shared weights and their own KV/conv state per pass.
2. nemochonk (28, 7.7M; not in our llama.cpp, header only): 3 hyper-connection streams, 32 gated delta net layers, 8 sparse attention layers with indexer (top 2048), latent MoE 512/10, sigmoid router with bias.
3. deepseek41 (13, 5.7M), deepseek4 (6, 2.4M): 4 hyper-connection streams with Sinkhorn (20 iterations), one shared 512 KV head, grouped low-rank output, sinks, window 128 plus compressed attention with indexer (top 512), clamped SwiGLU. V4: hash-routed layers. V4.1: n-gram memory table.
4. lfm2moe (12, 4.7M), lfm2 (15, 4.3M), lfm3 (27, 4.0M): short convolution layers between attention layers, q/k norm; lfm2moe adds MoE; lfm3 adds per-head output gate, post norms, window pattern with its own rope base. One implementation covers three, 13M together.
5. spark2_5 (23, 4.5M): qwen2 plus per-head sigmoid attention gate, window pattern with own rope base, GELU-gated FFN, head count per layer. Small step from Transformer.
6. gpt-oss (31, 4.0M): attention sinks, biases on attention/router/experts, window every second layer, softmax only over the chosen experts, clamped OAI SwiGLU, MXFP4, harmony format.
7. k2-horizon (25, 2.1M): grouped RMS norm, q/k norm per head, values from routed value experts, output gate log2(1+2^x), sigmoid MoE.
8. nemotron_h_moe (17, 2.1M), nemotron_h (0.09M): Mamba-2 and attention layers, squared ReLU, latent MoE.
9. bailingmoe3 / Ling 3 (25, 1.8M): delta attention layers (KDA) mixed with DeepSeek-style latent attention, output gate, sigmoid MoE.

## Under 1M
flint 0.71M (glm4moe-like plus attention sinks and window pattern: small step) | glm-dsa 0.54M (deepseek2 plus indexed sparse attention) | step35 0.41M (per-head sigmoid gate, window pattern, heads per layer, sigmoid MoE: close to spark2_5) | kimi-k3 0.30M (KDA, latent MoE, attention residuals) | granitehybrid 0.23M (Mamba-2 plus attention) | llama4 0.19M (no rope every 4th layer, chunked window) | kimi-linear 0.19M (KDA) | gemma3n 0.19M | apertus 0.16M (xIELU-type FFN without gate, q/k norm) | minimax-m3 0.15M (block-sparse attention with indexer) | plamo3 0.14M (q/k and post norms, window, joined SwiGLU) | command-r 0.13M and cohere2 0.07M (LayerNorm, attention and FFN parallel) | jamba, rwkv7 0.10M | mimo2 0.07M (sinks, window) | falcon-h1 0.07M | afmoe 0.07M (gate, post norms, window) | arcee 0.02M (llama with squared-ReLU FFN).
Not in our llama.cpp, only the name is known: hy_v4_flash 0.86M, ergo 0.55M, minicpm5_moe 0.44M, hyv4 0.33M (hy_v4 is there: hyper-connections plus indexer), gigachat4 0.28M, mistral5 0.19M, ernie5_5 0.07M. nanbeige (0.47M) is llama whose layers run num_loops times, with separate KV per loop.

Best order by downloads per effort: gpt-oss, spark2_5 (then step35, flint: per-head gate, sinks), the lfm family, then inkling2_loop (most downloads, but large).
Being added by coverage as names, because they compute the same as something we have, each only if a tiny random model gives llama.cpp's tokens: qwen2vl, qwen3vl, qwen3vlmoe (text only), mistral4, hy_v3, mellum, dots1, bailingmoe2, ernie4_5-moe, hunyuan-moe, exaone, exaone4, minimax-m2.
Not for us although popular: strata-ple (another engine's format of Qwen4), dflash/eagle3 drafts, audio, image and embedding files. Tensor types 142/143 (Prism's own, Ternary-Bonsai) cannot be read; use their Q2_0 file.
