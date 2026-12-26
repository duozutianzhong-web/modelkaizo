# probe.py ENGINE_FOLDER: puts a clock around what the engine asks of the system, and prints the sums after each answer (a copy of the source, not the source)
import re, sys
folder = sys.argv[1] + '/src/'; names = []
def change(file, pairs):
    s = open(folder + file, encoding='utf-8').read()
    for a, b in pairs: assert a in s, a; s = s.replace(a, b)
    open(folder + file, 'w', encoding='utf-8', newline='\n').write(s)
def clock(start, name): names.append(name); return start, f'{start} Clock clock_({len(names) - 1});'
change('platform.cpp', [clock(a, b) for a, b in (('void File::sync() {', 'sync'), ('void replace_file(const std::string& from, const std::string& to) {', 'replace_file'), ('void File::write_at(const void* src, size_t n, uint64_t off) {', 'write_at'), ('void File::open(const std::string& path, bool direct) {', 'open'), ('void File::create(const std::string& path) {', 'create'), ('void File::open_rw(const std::string& path, bool direct) {', 'open_rw'), ('void File::close() {', 'close'), ('size_t File::load(void* dst, size_t n, uint64_t off) const {', 'load'))]
       + [clock(a, b) for a, b in (('void* big_alloc(size_t n) {', 'big_alloc'), ('void big_free(void* p, size_t', 'big_free')) if b == 'big_alloc'])
s = open(folder + 'platform.cpp', encoding='utf-8').read()
for a, b in (('Working::Working() {', 'Working begins'), ('Working::~Working() {', 'Working ends')):
    if a in s: change('platform.cpp', [clock(a, b)])
change('server.cpp', [clock('bool send_all(Sock s, const std::string& d) {', 'send')])
change('chat.cpp', [('try { Working working; last = answer(a); }', 'clocks(false); try { const double from_ = now_s(); { Working working; last = answer(a); } std::fprintf(stderr, "PROBE answer %.3f\\n", 1000 * (now_s() - from_)); clocks(true); }'),
    ('storing_ = true; l.unlock(); try { store(); }', 'storing_ = true; l.unlock(); try { clocks(false); const double from_ = now_s(); store(); std::fprintf(stderr, "PROBE store %.3f\\n", 1000 * (now_s() - from_)); clocks(true); }')])
# by file: the model, the n-gram table, .kv and .rec; writes that make a file longer apart from the others
for k in ('model', 'table', 'kv', 'rec', 'other'): names += [f'{k}: read', f'{k}: write', f'{k}: write, grows']
at = names.index('model: read')
change('platform.cpp', [('size_t File::load(void* dst, size_t n, uint64_t off) const {', f'size_t File::load(void* dst, size_t n, uint64_t off) const {{ Clock file_({at} + 3 * kind_(path_));'),
    ('void File::write_at(const void* src, size_t n, uint64_t off) {', f'void File::write_at(const void* src, size_t n, uint64_t off) {{ Clock file_({at} + 3 * kind_(path_) + (off + n > size() ? 2 : 1));')])
s = open(folder + 'platform.h', encoding='utf-8').read(); at = s.index('namespace mk {') + len('namespace mk {')
open(folder + 'platform.h', 'w', encoding='utf-8', newline='\n').write('#include <atomic>\n#include <chrono>\n#include <cstdio>\n' + s[:at] + '''
inline int kind_(const std::string& p) { const auto end = [&](const char* e) { const std::string x = e; return p.size() >= x.size() && p.compare(p.size() - x.size(), x.size(), x) == 0; }; return end(".mkp") ? 0 : end(".gguf") ? 1 : end(".kv") ? 2 : end(".rec") ? 3 : 4; }
inline std::atomic<long long> spent_[40]; inline std::atomic<int> times_[40];
struct Clock { int i; std::chrono::steady_clock::time_point t = std::chrono::steady_clock::now(); Clock(int n) : i(n) {} ~Clock() { spent_[i] += (std::chrono::steady_clock::now() - t) / std::chrono::nanoseconds(1); times_[i]++; } };
inline void clocks(bool show) {
    static const char* const names[] = {''' + ', '.join(f'"{n}"' for n in names) + '''}; int i = 0;
    for (auto n : names) { if (show && times_[i]) std::fprintf(stderr, "PROBE - %s: %.3f %d\\n", n, spent_[i] / 1e6, times_[i].load()); spent_[i] = 0; times_[i] = 0; i++; }
    std::fflush(stderr);
}
''' + s[at:])
