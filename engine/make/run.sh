#!/bin/bash
# Makes the experts of layers FIRST to LAST in our own format: MODEL=today.mkp engine/make/run.sh FIRST LAST
# Needs AVX-512, 4 cores, 15 GB of RAM, today's model with its n-gram file beside it and, in WORK (build-make here if not given), 0.9 GB of disk for each layer and 2.5 GB more.
# KINDS: bits of gate, up and down; one WORK for each. 334+3 if not given: 334, and for layers that this makes larger than today `down` in 3 bits as well.
# Leaves WORK/out/layer-N.groups, with that layer-N.down3.groups, and layer-N.sha256 of both; a layer with its sha256 is finished. To have only the second made for older ones, delete their sha256. LOCK: a file to hold while the engine runs, where others use it too. Goes on where it was stopped.
set -eu -o pipefail
first=$1 last=$2 here=$(cd "$(dirname "$0")" && pwd) passages=200
WORK=${WORK:-$here/../../build-make}
mkdir -p "$WORK/out" "$WORK/bin"; WORK=$(cd "$WORK" && pwd); inputs=$WORK/inputs-$first-$last LOCK=${LOCK:-$WORK/lock}
[ -f "${MODEL:-}" ] || { echo "MODEL has to name today's model file"; exit 1; }
cmake -S "$here/.." -B "$WORK/bin" >/dev/null; cmake --build "$WORK/bin" -j4 --target weights | tail -1
python3 -I "$here/texts.py" "$WORK/text"
printf '%s  %s\n' 166136f5abcf07f526f627bb465d24f668f2deb5c2633b462e0777c84750e6b7 "$WORK/text/calibration.txt" a2fa3295f3242fac2dd94ee667005a94ad9c1e431b156c6aa83574de0a73e0f8 "$WORK/text/starts.txt" | sha256sum -c --quiet  # the same text on every machine
left=() names=(); for ((l = first; l <= last; l++)); do [ -f "$WORK/out/layer-$l.sha256" ] || { left+=("$l"); names+=("blk.$l.ffn_gate_inp.weight"); }; done
if [ ${#left[@]} -gt 0 ]; then
  for n in "${names[@]}"; do [ -f "$inputs/$n.f16" ] || rm -rf "$inputs"; [ -f "$inputs/starts/$n.f16" ] || rm -rf "$inputs/starts"; done
  while [ "$(cat "$inputs/starts/done" 2>/dev/null || echo 0)" -lt 600 ]; do flock "$LOCK" "$WORK/bin/weights" record "$MODEL" "$WORK/text/starts.txt" "$inputs/starts" 600x32 240 "${names[@]}"; done
  while [ "$(cat "$inputs/done" 2>/dev/null || echo 0)" -lt $passages ]; do flock "$LOCK" "$WORK/bin/weights" record "$MODEL" "$WORK/text/calibration.txt" "$inputs" $passages 240 "${names[@]}"; done
fi
for l in ${left[@]+"${left[@]}"}; do "$WORK/bin/weights" make "$MODEL" "$WORK/original" "$inputs" $passages "$WORK/out" "${KINDS:-334+3}" "$l"; (cd "$WORK/out"; sha256sum "layer-$l".*groups > "layer-$l.new"; mv "layer-$l.new" "layer-$l.sha256"); rm -f "$inputs/blk.$l.ffn_gate_inp.weight.f16" "$inputs/starts/blk.$l.ffn_gate_inp.weight.f16"; done
cd "$WORK/out"
cat $(seq -f 'layer-%g.sha256' "$first" "$last")
