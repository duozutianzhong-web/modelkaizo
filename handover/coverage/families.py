import json,sys,urllib.parse,time,importlib.util
sp=importlib.util.spec_from_file_location('cm','/home/user/modelkaizo/.claude/worktrees/agent-a97179dc3d380407f/tools/check_models.py'); cm=importlib.util.module_from_spec(sp); sp.loader.exec_module(cm)
fam="Qwen3.8 Qwen3.6 Qwen3-Next Qwen3-235B Qwen2.5-7B Qwen3-Coder Llama-4 Llama-3.3 Llama-3.1-8B Llama-3.2 Mistral Ministral Devstral Magistral Mixtral Mistral-Nemo Gemma-4 gemma-3 gemma-2 gemma-3n DeepSeek-V4 DeepSeek-V3 DeepSeek-R1 DeepSeek-V2 GLM-5 GLM-4 Kimi MiniMax gpt-oss Phi-4 Phi-3 Phi-5 granite-4 granite-3 Command-R c4ai-command aya Nemotron Hunyuan Hy ERNIE EXAONE Falcon OLMo SmolLM InternLM llm-jp Swallow Sarashina PLaMo ELYZA stockmark rinna ABEJA LFM2 LFM3 Muse-Glimmer Inkling NemoChonk Spark-X Yi- StarCoder Seed-OSS Baichuan Jamba MiMo Ling- Ring- Solar Apertus Dolphin Hermes abliterated uncensored TinyLlama Zephyr Vicuna WizardLM CodeLlama StableLM Bonsai BitNet dots Step- AFM Trinity Grok OpenReasoning Cydonia Kanana HyperCLOVA Mellum Nanbeige Bamba RWKV Mamba Minerva EuroLLM Teuken Viking Sailor SEA-LION Typhoon Karakuri calm3 Gemma-2-JPN Ornith k2-horizon flint gigachat".split()
seen={}
for f in fam:
    u="https://huggingface.co/api/models?"+urllib.parse.urlencode([("filter","gguf"),("search",f),("sort","downloads"),("limit","25")]+[("expand[]",x) for x in ["gguf","downloads","pipeline_tag"]])
    d=json.loads(cm.fetch(u)[0])
    for m in d:
        g=m.get("gguf") or {}; seen.setdefault(m["id"],dict(id=m["id"],downloads=m.get("downloads",0),tag=m.get("pipeline_tag"),arch=g.get("architecture"),total=g.get("total"),family=f))
    time.sleep(1.2)
json.dump(sorted(seen.values(),key=lambda m:-m["downloads"]),open(sys.argv[1],"w"),indent=0)
