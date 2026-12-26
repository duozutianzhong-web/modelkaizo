import sys; W,D=sys.argv[1:3]
def sub(f,to,pairs):
    s=open(f'{W}/engine/src/{f}').read()
    for a,b in pairs: assert s.count(a)==1,(f,a,s.count(a)); s=s.replace(a,b)
    open(f'{D}/{to}','w').write(s)
sub('pack.cpp','pack.cpp',[
 ('Buffer b(m.bytes); const size_t st = group_layout(m.fmt, m.nc).stride;',''),
 ('pool.dynamic(m.nr / kRows, 64, [&](int a, int e) { pack_mat(t, uint64_t(a) * kRows, std::min(e * kRows, m.rows) - a * kRows, b.p + st * a); });','(void)pack_mat;'),
 ('out.write_at(b.p, m.bytes, pos); d.mats','d.mats'),
 ('std::vector<uint8_t> b(64 << 20);',''),
 ('for (uint64_t o = 0; o < t.bytes(); o += b.size()) { size_t n = std::min<uint64_t>(b.size(), t.bytes() - o); g.files[t.file]->read_at(b.data(), n, t.offset + o); out.write_at(b.data(), n, pos + o); }',''),
 ('pool.dynamic(ne, 4, [&](int a, int e) {','if (0) pool.dynamic(ne, 4, [&](int a, int e) {')])
sub('weight_store.cpp','weight_store.cpp',[
 ('for (uint64_t o = 0; o < bytes; o += 32 << 20) direct_.read_at(p + o, align_up(std::min<uint64_t>(bytes - o, 32 << 20), kPage), off + o);','(void)off;'),
 ('init_cache(ram > all ? ram - all : 0, layers); read_ahead();','std::printf("  budget for weights %.2f resident %.2f (streamed layers %zu, buffer %.2f x %d) least %.2f lend %.2f", ram/1e9, all/1e9, stream_.size(), slot/1e9, kPlaces, least/1e9, lend/1e9); init_cache(ram > all ? ram - all : 0, layers);'),
 ('arena_.reset(total);','std::printf(" | cache %.2f GB, %zu slots:", total/1e9, (size_t)nslots_); for (auto& q : pools_) std::printf(" %dx%.2fMB", q.count, q.bytes/1e6); std::printf("\\n");'),
 ('for (int k = 0; k < n; k++) t.emplace_back(','for (int k = 0; k < 0; k++) t.emplace_back('),
 ('uint8_t* at = arena_.p;','uint8_t* at = nullptr;')])
