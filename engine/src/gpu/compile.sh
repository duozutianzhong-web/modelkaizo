#!/bin/bash
# Turns every shader here and in tests/gpu, or those that are named, into words the engine is built with: NAME.comp into NAME.inl beside it. Needs glslang-tools and spirv-tools; only for who changes a shader.
set -e; H=$(cd "$(dirname "$0")" && pwd); T=$(mktemp -d); trap 'rm -r $T' EXIT; [ $# -gt 0 ] || set -- "$H"/*.comp "$H"/../../tests/gpu/*.comp
for f; do n=$(basename "$f" .comp); echo "// Made by compile.sh from $n.comp. Do not edit." > $T/o; for d in "" DOT; do [ -n "$d" ] && ! grep -q "ifdef DOT" "$f" && continue
  glslangValidator -V --quiet -I"$H" --target-env vulkan1.1 ${d:+-D$d} "$f" -o $T/a.spv; spirv-opt -O $T/a.spv -o $T/b.spv; spirv-val --target-env vulkan1.1 $T/b.spv
  echo "static const uint32_t k_$n${d:+_dot}[] = {" >> $T/o; od -An -v -tx4 -w32 $T/b.spv | sed 's/ \([0-9a-f]\{8\}\)/0x\1,/g' >> $T/o; echo "};" >> $T/o
done; mv $T/o "${f%.comp}.inl"; done
