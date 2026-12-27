#!/bin/bash
# Turns the shaders beside it, or those of the folder that is named (as seen from here), into words.inl, which the engine is built with. Needs glslang-tools and spirv-tools; only for who changes a shader.
set -e; cd "$(dirname "$0")"; H=$PWD; cd "$H/$1"; T=$(mktemp -d); O=words.inl; echo "// Made by compile.sh from the .comp files. Do not edit." > $T/o
for f in *.comp; do n=${f%.comp}; for d in "" DOT; do [ -n "$d" ] && ! grep -q "ifdef DOT" $f && continue
  glslangValidator -V --quiet --target-env vulkan1.1 -I"$H" ${d:+-D$d} $f -o $T/a.spv; spirv-opt -O $T/a.spv -o $T/b.spv; spirv-val --target-env vulkan1.1 $T/b.spv
  echo "static const uint32_t k_$n${d:+_dot}[] = {" >> $T/o; od -An -v -tx4 -w32 $T/b.spv | sed 's/ \([0-9a-f]\{8\}\)/0x\1,/g' >> $T/o; echo "};" >> $T/o
done; done; mv $T/o $O; wc -c $O
