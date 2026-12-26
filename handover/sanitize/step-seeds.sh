cd /tmp/claude-0/s/353313142956/scratchpad/sanitize; mkdir -p sd
for m in qwen4-float qwen4-mixed; do rm -f sd/m.* sd/s; ./asan/modelkaizo eval tiny/$m.mkp --ids tiny/ids.txt --ram 1 --ctx 256 --batch 64 --threads 2 --gen 3 --kv sd/m --save sd/s > sd/$m.log 2>&1; echo "$m $?"; ls -la sd | grep " m\.\| s$"
python3 - $m <<'P'
import sys,struct,os
m=sys.argv[1]; r=lambda p: open(p,'rb').read() if os.path.exists(p) else b''
a,b,c=r('sd/s'),r('sd/m.kv'),r('sd/m.rec'); open('seeds/state-'+m,'wb').write(b''.join(struct.pack('<I',len(x))+x for x in (a,b,c))); print(m,len(a),len(b),len(c))
P
done; rm -f sd/m.* sd/s
P=../ref/venv/bin/python; for g in tiny/*.gguf; do $P -c "
import gguf,sys; r=gguf.GGUFReader(sys.argv[1]); print(sys.argv[1], r.data_offset)" $g; done
