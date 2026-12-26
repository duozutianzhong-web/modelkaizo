#!/bin/bash
# get.sh NAME REPO: tokenizer files -> dat/NAME.json.xz (reference) and dat/NAME.mkp.xz (what the engine reads)
S=/tmp/claude-0/s/353313142956/scratchpad; T=$S/tokenizers; n=$1; r=$2; w=/dev/shm/mktok-$n; mkdir -p $w/hf; cd $w
for f in config.json tokenizer.json tokenizer_config.json special_tokens_map.json added_tokens.json tokenizer.model generation_config.json chat_template.jinja; do
  c=$(curl -sL -o hf/$f -w '%{http_code}' https://huggingface.co/$r/resolve/main/$f); [ "$c" = 200 ] || rm -f hf/$f
  if [ "$c" = 429 ]; then echo "$n: rate limited at $f"; sleep 60; curl -sfL -o hf/$f https://huggingface.co/$r/resolve/main/$f; fi
done
ls hf | tr '\n' ' '
cd $S/lcpp/src/vendor/llama.cpp && PYTHONDONTWRITEBYTECODE=1 PYTHONPATH=$T/py $S/ref/venv/bin/python convert_hf_to_gguf.py --vocab-only --outfile $w/v.gguf $w/hf > $w/log 2>&1 || { echo "$n: conversion failed"; tail -3 $w/log; }
cd $w; [ -f v.gguf ] && $S/ref/venv/bin/python -I $T/src/togguf.py $T/src $S/lcpp/src/vendor/llama.cpp/gguf-py $w/v.gguf $w/$n.mkp && xz -T2 -4 -c $n.mkp > $T/dat/$n.mkp.xz
[ -f hf/tokenizer.json ] && xz -T2 -4 -c hf/tokenizer.json > $T/dat/$n.json.xz
[ -f hf/tokenizer.model ] && cp hf/tokenizer.model $T/dat/$n.spm
cp hf/tokenizer_config.json $T/dat/$n.config.json 2>/dev/null; cp hf/config.json $T/dat/$n.model.json
cd /; rm -rf $w; ls -la $T/dat/$n.* | awk '{printf "%s %s  ", $5, $9}'; echo
