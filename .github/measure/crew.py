# crew.py ENGINE_FOLDER: lets a copy of the engine say how many threads each pass had, and when
import sys
p = sys.argv[1] + '/src/layers.cpp'; s = open(p, encoding='utf-8').read(); a = '    if (m.fewer_ && n_ <= Crew::kTokens) m.crew_.done'; assert a in s
s = '#include <chrono>\n#include <cstdio>\n' + s.replace(a, '    std::fprintf(stderr, "CREW %d %lld\\n", m.pool.size(), (long long)(std::chrono::system_clock::now().time_since_epoch() / std::chrono::milliseconds(1))); std::fflush(stderr);\n' + a)
open(p, 'w', encoding='utf-8', newline='\n').write(s)
