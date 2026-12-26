#!/bin/bash
# build.sh WORKTREE/engine : rec, with a copy of layers.cpp that also scores every token exactly for each guess
set -e; cd "$(dirname "$0")"
python3 -I - "$1/src/layers.cpp" <<'P'
import sys
s=open(sys.argv[1]).read()
a="    // The shares are turned back into logits, up to a constant.\n"; assert s.count(a)==1
s=s.replace(a,"    if (g_exact) { static std::vector<float> all; all.resize(head_.nr); pool.dynamic(G, 64, [&](int a, int e) { K.matmul(head_, &in, 1, all.data() + size_t(a) * kRows, head_.nr, a, e); }); best(all.data(), vocab, 32, g_full); double z = 0; for (int i = 0; i < vocab; i++) z += std::exp(double(all[i]) - g_full[0].first); g_lse = std::log(z) + g_full[0].first; }\n"+a)
s=s.replace("namespace mk {","namespace mk {\nstd::vector<std::pair<float, int>> g_full; double g_lse = 0; bool g_exact = false;",1); open("layers_rec.cpp","w").write(s)
P
g++ -std=c++20 -O3 -w -I "$1/src" rec.cpp layers_rec.cpp -o rec/rec "$1/build/libmk.a" -lpthread
