#!/bin/bash
# How early does the model know a word where the look-ahead block fails, and what would a small matrix gain?
#   bash go.sh REPOSITORY MODEL.mkp [GB of RAM, 5] [longest recording in s, 900] [words a reply, 600]
# Writes only into ./early-out (about 0.6 GB; can be deleted afterwards) and prints at most 10 KB. Needs cmake, g++ and python3 with numpy.
set -e; here=$(cd "$(dirname "$0")" && pwd); repo=$(cd "$1" && pwd); model=$(realpath "$2"); mkdir -p early-out; cd early-out
python3 -c 'import numpy' || { echo 'python3 needs numpy: python3 -m pip install numpy'; exit 1; }
rm -rf src; mkdir src; cp -r "$repo/engine" "$repo/web" src/; (cd src && patch -p1 -s < "$here/watch.patch")
cmake -S src/engine -B build -DCMAKE_BUILD_TYPE=Release > build.txt; cmake --build build --target mk -j"$(nproc)" >> build.txt; g++ -O2 -std=c++20 -Isrc/engine/src "$here/rec.cpp" build/libmk.a -o rec -lpthread
./rec "$model" "${3:-5}" words.rec "$here/prompts.txt" "${5:-600}" "${4:-900}" 2> replies.txt | tee result.txt
grep -c '^reply' replies.txt; python3 "$here/judge.py" words.rec | tee -a result.txt
