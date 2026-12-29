#!/bin/bash
# Turns the shaders beside it, or those of the folder that is named (as seen from here), into words.inl, which the engine is built with. Needs glslang-tools and spirv-tools; only for who changes a shader.
set -e; cd "$(dirname "$0")"; H=$PWD; cd "$H/$1"; T=$(mktemp -d); O=words.inl; echo "// Made by compile.sh from the .comp files. Do not edit." > $T/o
awk '/IQ3(XXS|S)\[(256|512)\]/ { big = /512/; printf "const uint %s[%d] = uint[](", big ? "large" : "small", big ? 512 : 256; on = 1; n = 0; next } on && /}/ { print ");"; on = 0 }
  on { k = split($0, e, ","); for (i = 1; i < k; i++) { v = 0; for (j = 3; j >= 0; j--) { c = int(e[i] / 8 ^ j) % 8; v = v * 256 + (big ? 2 * c + 1 : c == 7 ? 62 : 8 * c + 4) } printf "%s%du", n++ ? "," : "", v } }' "$H/../iq_tables.h" > $T/books.glsl  # four sizes to a word
awk '/IQ2XXS\[256\]/ { printf "const uint tiny[512] = uint[]("; on = 1; next } on && /}/ { print ");"; on = 0 }
  on { k = split($0, e, ","); for (i = 1; i < k; i++) for (h = 0; h < 2; h++) { v = 0; for (j = 3; j >= 0; j--) { c = int(e[i] / 4 ^ (4 * h + j)) % 4; v = v * 256 + (c == 2 ? 43 : c ? 25 : 8) } printf "%s%du", n++ ? "," : "", v } }' "$H/../iq_tables.h" > $T/tiny.glsl  # two words for an entry
for f in *.comp; do n=${f%.comp}; for d in "" DOT; do [ -n "$d" ] && ! grep -q "ifdef DOT" $f && continue
  glslangValidator -V --quiet --target-env vulkan1.1 -I"$H" -I$T ${d:+-D$d} $f -o $T/a.spv; spirv-opt -O $T/a.spv -o $T/b.spv; spirv-val --target-env vulkan1.1 $T/b.spv
  echo "static const uint32_t k_$n${d:+_dot}[] = {" >> $T/o; od -An -v -tx4 -w32 $T/b.spv | sed 's/ \([0-9a-f]\{8\}\)/0x\1,/g' >> $T/o; echo "};" >> $T/o
done; done; mv $T/o $O; wc -c $O
