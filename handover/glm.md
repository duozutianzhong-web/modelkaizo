# GLM-5.3-Flash (`glm5-next`): state of the check without the whole file

**Status.** Nothing is committed. `glm.patch` (against c6ecc7b) has never been compiled or run: the build queue did not get to it. The survey of public headers is done. Not started: running real shapes through the C++ code, reading single tensors, a run of a small public model.

## Public files (headers read by range request, 33 MB in all)
100 variants from https://huggingface.co chosen, 95 read. The 5 of `orcarouter/GLM-5.3-Flash-Uncensored-GGUF` are gated (401), left alone.
Uncensored files whose tensor names and types the engine knows (read from the code, not run), GB of the whole file, all with look-ahead layer (MTP) unless noted:

| Repository | Variants |
|---|---|
| huihui-ai/Huihui-GLM-5.3-Flash-abliterated-GGUF | UD-IQ2_XXS 101.8, **UD-Q2_K_XL 108.7**, UD-IQ3_XXS 120.4, up to UD-Q6_K_XL 291.8 |
| axi0mX/GLM-5.3-Flash-Uncensored-GGUF | IQ2_XXS 102.1, Q2_K_XL 108.9, IQ3_XXS 120.6 |
| BoldingBuilds/orcarouter_GLM-5.3-Flash-Uncensored-GGUF | IQ2_XXS 97.1, IQ2_S 107.5, IQ2_M 121.6, IQ3_XXS 134.3 |
| mrfakename/GLM-5.3-Flash-abliterated-GGUF | UD-Q2_K_XL 108.7 |
| peasantsmith/GLM-5.3-Flash-Maya-GGUF, DmitryDB/...-abliterated-Maya-GGUF | S24 94.7, S-v2 96.5, M 116.0 |
| SyndicateLabs/GLM-5.3-Flash-CYBERSECURITY-GGUF | IQ2_M 115.5 (no MTP), IQ2_M-MTP 121.9 |

Shapes: 46 blocks (45 + MTP), width 4096, vocabulary 154880, 288 experts, 8 used, ff 2048, first 3 layers dense, 34 linear and 11 sparse-attention layers, context 1M. UD-Q2_K_XL: experts 99.0 GB in 42 layers, one 8.06-10.88 MB; MTP layer 2.62 GB experts + 0.16; always needed 6.45 GB; embedding table 0.44 GB.

## Differences found
1. **Wrong result: main file + separate `mtp-*.gguf`** (ggml-org, vultr). By reading the code: metadata is first-file-wins, so block_count 45 minus nextn 1 gives 44 layers; tensors are last-wins, so the MTP file's embedding and output tables (Q4_0 in one of ggml-org's) replace the main ones. MTP file first avoids both. Fix belongs in gguf.cpp/pack.cpp: largest block_count, first tensor wins. Main file alone is fine, without guesses.
2. Types the engine refuses: IQ1_S, IQ1_M (all "IQ1" files, Maya-XS), I8/I32, type 25, 40, 43, 50 (NVFP4, QTIP, FLUTE and similar).
3. Other tensor names, so refused as "missing": antirez and jucee (`kda_*`; antirez also other metadata keys), vcruz305 (`indexer_compressor_*` without `.weight`), patrickbdevaney REAP50 IQ3_M (`hc_*` without `.weight`).
4. Pruned files with 128, 144 or 152 experts exist (46.7-102.6 GB); expert_count is read from the file. They are other models with other output.
5. `general.architecture` is `glm5next` or `glm-dsa` in later shards of some huihui/Maya files; the first shard says `glm5-next`, so pass shard 1 first.
6. No surveyed file has `kpool_select_tail=false`, but glm5.cpp ignores that key; it should refuse false. No file has `nextn.embed_tokens` or `nextn.shared_head_head`.

glm5.cpp was compared by reading with transformers' `modeling_glm5_next.py` and llama.cpp's `glm5-next.cpp`: mHC, linear attention, MLA, indexer, MoE and MTP agree. Small deviations: 8-bit index keys (only which 512 blocks are chosen beyond 2048 tokens), latents as half floats, about 1e-7 rounding in expert weights.

## Template and function calls
The official template and the one in the GGUF differ in text but rendered the same in 13 test conversations. Layout, levels (Low, High, everything else Max), history and the splitting rule fit chat_format.cpp. The template always opens with `<think>`; "off" in the engine is `<think></think>` with Low. Stops: 154820, 154827, 154829.
- Start: `[gMASK]<sop><|system|>Reasoning Effort: X<|system|>\n# Tools...<|system|>other instructions<|user|>`; signatures are bare JSON.
- Call: `<tool_call>NAME<arg_key>K</arg_key><arg_value>V</arg_value></tool_call>`; result: `<|observation|><tool_response>R</tool_response><|assistant|><think>`.

At c6ecc7b GLM counts as a model without functions. The patch puts the call format into `ChatFormat` (`functions`, `begun`, `calls`, `argument_done`), uses it in chat.cpp for Qwen4 and GLM, and adds tests. Qwen4's text is meant to stay byte-identical: check that. At least 9 other worktrees also changed chat.cpp.

## Speed, UD-Q2_K_XL (from real sizes, no guesses; hit rates are assumptions, not measured)
2.75 GB of experts per token. Tokens/s by SSD alone:

| Experts found in RAM | 2 GB/s | 5 GB/s | 7 GB/s |
|---|---|---|---|
| 0% | 0.73 | 1.82 | 2.54 |
| 50% | 1.45 | 3.64 | 5.09 |
| 90% | 7.27 | 18.2 | 25.5 |

- By hand, unchecked: at 32 GB about 24 GB are left for experts (a quarter of them), at 16 GB about 8 GB (8%). At 8 GB about 2 GB of the always-needed weights must also be read per pass: about 0.4 / 1.1 / 1.5 tokens/s.
- Memory limits too: 9.2 GB are read from RAM per token, so with everything in RAM 60 GB/s gives 6.5 tokens/s and 90 GB/s 9.8. 100 tokens/s needs about 920 GB/s without guesses. It is out of reach on such PCs with unchanged output; accepted guesses and better expert reuse only narrow the gap.

## Next steps
1. Compile the patch, run all tests, compare Qwen4 ids before and after.
2. Fix the main + MTP pair and refuse `kpool_select_tail=false`.
3. Dry run with real shapes (tools below; dry/ was never compiled): does 8 GB start, how many layers are streamed, slots per expert size (mixed sizes each reserve 96).
4. Range requests for hc_* scale/base, ssm_a, exp_probs_b, ape; are the F32 matrices exact in bf16 (otherwise twice the RAM)?
5. Small public model `M0STAFAz/GLM-5.3-Flash-0.1B-A0.1B-F16.gguf` against llama.cpp (size unchecked).

## Commands (`glm-tools.tar.gz`; run in its folder)
Needs `h1.gguf` there: the first shard of a UD-Q2_K_XL (9.4 MB, token lists), and `mkdir hdr sp`.
- `python3 -I py/list.py; python3 -I py/survey.py` survey into survey.json; `py/ana.py` differences (result: ana.txt); `py/speed.py` sizes and speed.
- `python3 -I py/sparse.py 'REPO|PATH' sp` GGUF files of true size with holes for the weights (about 110 KB on disk).
- `python3 dry/make.py WORKTREE dry; sh dry/build.sh` (adjust its paths), then `dry/dry OUT.mkp sp/*.gguf`.
- `VENV/python -I py/render.py` reference conversations from the templates (needs jinja2).
