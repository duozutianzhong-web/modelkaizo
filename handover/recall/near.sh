cd /tmp/claude-0/s/353313142956/scratchpad/recall; export OMP_NUM_THREADS=2
/tmp/claude-0/s/353313142956/scratchpad/ref/venv/bin/python tools/near_all.py /tmp/claude-0/s/353313142956/scratchpad /home/user/models/qwen4/moe.gguf token_embd.weight out/near_q4.json facts/all_q.txt > out/near.log 2>&1
/tmp/claude-0/s/353313142956/scratchpad/ref/venv/bin/python tools/near_all.py /tmp/claude-0/s/353313142956/scratchpad /home/user/models/small/Qwen3-0.6B-Q8_0.gguf token_embd.weight out/near_q3.json facts/all_q.txt >> out/near.log 2>&1
