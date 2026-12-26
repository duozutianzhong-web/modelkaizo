#!/bin/bash
# Where does the time of a copied or corrected answer go? One line for each pass of the decoder, and a table of the time lost by cause.
#   bash go.sh REPOSITORY MODEL.mkp [GB of RAM, 5] [tokens, 60 and 400] [other options of eval, like --threads 4]
# Writes only into ./copy-out (can be deleted afterwards). Nothing else should compute meanwhile. Needs cmake, g++ and python3.
set -e; here=$(cd "$(dirname "$0")" && pwd); repo=$(cd "$1" && pwd); model=$(realpath "$2"); ram=${3:-5}; tokens=${4:-60 400}; shift $(($# < 4 ? $# : 4)); mkdir -p copy-out; cd copy-out
rm -rf src; mkdir src; cp -r "$repo/engine" "$repo/web" src/; (cd src && patch -p1 -s < "$here/passes.patch")
cmake -S src/engine -B build -DCMAKE_BUILD_TYPE=Release > build.txt; cmake --build build --target modelkaizo -j"$(nproc)" >> build.txt
python3 "$here/prompts.py" .
for n in $tokens; do for p in rooms.text code.text python.ask table.ask japanese.ask; do
  echo; echo "=== $p, $n tokens"; MK_PASSES=$p.$n.passes ./build/modelkaizo eval "$model" --"${p#*.}" "$p" --gen "$n" --ram "$ram" "$@" > "$p.$n.out" 2>&1 || { tail -3 "$p.$n.out"; continue; }
  python3 "$here/table.py" "$p.$n.passes" "$p.$n.out" | tee "$p.$n.table"
done; done
