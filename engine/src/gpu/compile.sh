#!/bin/bash
# Turns the shaders beside it into words.inl, which the engine is built with. Needs glslang-tools and spirv-tools; only for who changes a shader.
set -e; cd "$(dirname "$0")"; T=$(mktemp -d); O=words.inl; echo "// Made by compile.sh from the .comp files. Do not edit." > $T/o
# The codebooks and value tables come from the engine's own sources.
{ for n in "BOOK256 256 kGridIQ3XXS ../iq_tables.h" "BOOK512 512 kGridIQ3S ../iq_tables.h"; do set -- $n; echo "const uint $1[$2] = uint[]("; sed -n "/ $3\[/,/};/p" $4 | sed '1d;$d' | tr -d ' \n' | sed 's/,$//'; echo ");"; done
  echo "const int VALUES[64] = int[]("; sed -n '/^const int8_t kLut\[/,/^};/p' ../qmat.cpp | sed '1d;$d' | tr -d ' {}\n' | sed 's/,$//'; echo ");"; echo "const float UNIT[4] = float[](0.25, 1.0, 1.0, 0.125);"; } > $T/books.glsl
for f in *.comp; do n=${f%.comp}; for d in "" DOT; do [ -n "$d" ] && ! grep -q "ifdef DOT" $f && continue
  glslangValidator -V --quiet --target-env vulkan1.1 -I$T ${d:+-D$d} $f -o $T/a.spv; spirv-opt --eliminate-dead-functions --eliminate-local-single-block --eliminate-dead-code-aggressive --compact-ids $T/a.spv -o $T/b.spv; spirv-val --target-env vulkan1.1 $T/b.spv
  echo "static const uint32_t k_$n${d:+_dot}[] = {" >> $T/o; od -An -v -tx4 -w32 $T/b.spv | sed 's/ 0*\([0-9a-f][0-9a-f]*\)/0x\1,/g' >> $T/o; echo "};" >> $T/o
done; done; mv $T/o $O; wc -c $O
