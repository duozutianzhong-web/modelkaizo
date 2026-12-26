# coverage: which models can be used as soon as they are installed

Aim: whoever installs any popular GGUF model can use it at once. Check without downloading weights, close the gaps by downloads.
Patch: coverage.patch (against 68898f6, three wip commits). Tools and lists: coverage/.

## State: nothing has been compiled or run
My builds waited for the machine lock from 09:09 until the handover and never got a turn. So the C++ in the patch has never been
through a compiler; expect compile errors. No unit test, no engine run, no comparison of numbers. Only the Python tools have run.

Finished and used
- tools/check_models.py without --engine: 150 most downloaded models (all headers read), split files included. With --engine it is untested.
- coverage/table.md: these 150 models. The last column is a PREDICTION from architecture name and tensor types, not an engine result.
- coverage/architectures.tsv: about 2,600 repositories grouped by architecture, with downloads. The list of missing architectures with
  what is special about each went to the lead as a message at 09:22 (and from there to the models team).

Written, not compiled
1. Names in kKinds (transformer.cpp): qwen2vl, qwen3vl, qwen3vlmoe (text only), mistral4, hy_v3, dots1, bailingmoe2, ernie4_5-moe,
   hunyuan-moe, mellum, minimax-m2, exaone, exaone4. Chosen by reading llama.cpp's graphs. make_tiny.py makes a tiny model for 11 of
   them (checked: the files are written; qwen3vl, qwen3vlmoe not tried). Keep a name only if coverage/expect.py says "same".
   This also changes known models: window layers now use magnitude 1 instead of rope_mag_ (llama.cpp does so for olmo2 with YaRN),
   and the latent-attention YaRN rule asks latent_ instead of the name deepseek2. Check olmo2, gemma2/3, phi3, deepseek2 with it.
2. Quantisation types: Q4_1, Q5_1, IQ1_S, IQ1_M, TQ1_0, TQ2_0, MXFP4, NVFP4, Q1_0, Q2_0, F8_E4M3 (gguf, qmat, three kernel files,
   test_kernels). New layouts Q4=13, Q5=14, Q2=15, K1=16. Q4_0 and IQ4_NL move from B8 to Q4 (4.5 instead of more bits); results
   should be bit-identical because the float operations are the same, but that must be shown. Old packs with B8 stay readable.
3. `modelkaizo check FILES [--ram GB] [--json 1]` (check.cpp): opens the model from its header alone (hollow WeightStore), says in
   Japanese what is missing, RAM, disk and a rough speed. The speed uses assumed 30GB/s RAM, 2GB/s SSD and (1-held)^6 for expert
   misses: a guess, not calibrated. check_models.py gives it hollow (sparse) files.

## How to test
- all.sh: build, test_kernels, then types.cpp, which compares dequant_row with ggml's own functions for 26 types (needs a built
  llama.cpp, libggml-base.so). Paths at the top of all.sh, expect.py and families.py belong to the old machine: adapt them.
- expect.py ENGINE ARCH[:YARN][:QUANT]... : tiny random model, 20 greedy tokens of llama-server against ours on avx512, avx2, scalar,
  with the smallest lead of the best token. It is written but has never run. New families go into expected.json afterwards.
- check_models.py --engine E --cache heads --dir hollow --list run1.txt --json out.jsonl --table table.md, then flag.txt (168
  repositories, one or two for each family; chosen by script, look through it for files that are not text models).

## Decisions
- Headers are untrusted: every length is bounded, nothing from a repository is run, Python runs with -I.
- One request at a time; Hugging Face allows 500 API and 3,000 file requests per 5 minutes and address.
- Drafts (dflash), mmproj, imatrix and vocab files are left out when choosing the file of a repository.

## Seen in the 150 models
- Prediction: 43 known architecture, 5 with the new names, 80 in work elsewhere (qwen35, qwen35moe, gemma4, muse-glimmer), 22 missing.
- The popular GSQ-RCO files contain IQ1_S and IQ1_M; gpt-oss uses MXFP4.
- Types 142 and 143 (Ternary-Bonsai, Prism ML) and 147 to 149 (a Gyro file) are not in ggml and cannot be read; Prism also offers Q2_0.
- Tokenizer names that occur: qwen35, qwen4, gemma4, qwen2, joyai-llm, lfm2, inkling2, tekken-num3, spark2_5, glm4, gpt-4o, llama4,
  k2-horizon, hunyuan, dbrx. Not checked against ours; nothing has been sent to the helpers "tokenizers" and "formats" yet.

## Next steps
1. Compile, test_kernels, types.cpp. 2. expect.py for all names above plus YARN and quantised variants; greedy ids of real models
before and after at 5GB (avx512, avx2) because of the Q4 layout. 3. First real table with --engine, then flag.txt and all quantisations.
4. Tell tokenizers and formats what fails. 5. README: short Japanese list of families that work, from the real table only.
6. Merge: "convert" rewrites pack.cpp (redo plan_pack on its make_plan; use its gguf_parts so that check finds the other parts of a
split file), "sanitize" adds shape checks, agent-af5e205d adds qwen35 names to kKinds, one helper rewrites book3 in kernels_avx512.cpp.
Faults found in other parts: none confirmed.
