#include "gguf.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <stdexcept>

#include "iq_tables.h"

namespace mk {

const char* gtype_name(uint32_t t) {
    switch (t) {
        case G_F32: return "F32"; case G_F16: return "F16"; case G_BF16: return "BF16"; case G_Q8_0: return "Q8_0";
        case G_Q4_0: return "Q4_0"; case G_Q5_0: return "Q5_0"; case G_Q3_K: return "Q3_K";
        case G_Q4_K: return "Q4_K"; case G_Q5_K: return "Q5_K"; case G_Q6_K: return "Q6_K"; case G_IQ3_XXS: return "IQ3_XXS";
        case G_Q2_K: return "Q2_K"; case G_IQ2_XXS: return "IQ2_XXS"; case G_IQ2_XS: return "IQ2_XS"; case G_IQ2_S: return "IQ2_S";
        case G_IQ3_S: return "IQ3_S"; case G_IQ4_NL: return "IQ4_NL"; case G_IQ4_XS: return "IQ4_XS";
        case G_Q4_1: return "Q4_1"; case G_Q5_1: return "Q5_1"; case G_IQ1_S: return "IQ1_S"; case G_IQ1_M: return "IQ1_M"; case G_TQ1_0: return "TQ1_0"; case G_TQ2_0: return "TQ2_0";
        case G_MXFP4: return "MXFP4"; case G_NVFP4: return "NVFP4"; case G_Q1_0: return "Q1_0"; case G_Q2_0: return "Q2_0"; case G_F8_E4M3: return "F8_E4M3";
        case G_I8: return "I8"; case G_I16: return "I16"; case G_I32: return "I32"; case G_I64: return "I64"; case G_F64: return "F64";
    }
    return "?";
}

GTypeInfo gtype_info(uint32_t t) {
    switch (t) {
        case G_F32: return {1, 4};
        case G_F16: case G_BF16: return {1, 2};
        case G_Q8_0: return {32, 34};
        case G_Q4_0: return {32, 18};
        case G_Q5_0: return {32, 22};
        case G_Q2_K: return {256, 84};
        case G_Q3_K: return {256, 110};
        case G_Q4_K: return {256, 144};
        case G_Q5_K: return {256, 176};
        case G_Q6_K: return {256, 210};
        case G_IQ2_XXS: return {256, 66};
        case G_IQ2_XS: return {256, 74};
        case G_IQ2_S: return {256, 82};
        case G_IQ3_XXS: return {256, 98};
        case G_IQ3_S: return {256, 110};
        case G_IQ4_NL: return {32, 18};
        case G_IQ4_XS: return {256, 136};
        case G_Q4_1: return {32, 20};
        case G_Q5_1: return {32, 24};
        case G_IQ1_S: return {256, 50};
        case G_IQ1_M: return {256, 56};
        case G_TQ1_0: return {256, 54};
        case G_TQ2_0: return {256, 66};
        case G_MXFP4: return {32, 17};
        case G_NVFP4: return {64, 36};
        case G_Q1_0: return {128, 18};
        case G_Q2_0: return {64, 18};
        case G_I8: case G_F8_E4M3: return {1, 1};
        case G_I16: return {1, 2};
        case G_I32: return {1, 4};
        case G_I64: case G_F64: return {1, 8};
    }
    throw std::runtime_error("unsupported tensor type " + std::to_string(t));
}

namespace {
constexpr uint64_t kMost = uint64_t(1) << 27;  // elements of a list, bytes of a text: more than any model has, so a damaged number does not take all memory
// Sequential reader over a file, 1MB at a time.
struct Reader {
    const GFile& f; uint64_t size, pos = 0, base = 0; std::vector<char> buf;
    explicit Reader(const GFile& file) : f(file), size(file.size) {}
    void bytes(void* dst, size_t n) {
        if (n > size - pos) throw std::runtime_error(f.path + " ends within its header: its download is not complete");
        auto* d = static_cast<char*>(dst);
        while (n) {
            if (pos < base || pos >= base + buf.size()) {
                base = pos; buf.resize(std::min<uint64_t>(1 << 20, size - pos)); f.read(buf.data(), buf.size(), base);
            }
            size_t k = std::min<size_t>(n, base + buf.size() - pos);
            std::memcpy(d, buf.data() + (pos - base), k); d += k; pos += k; n -= k;
        }
    }
    template <class T> T get() { T v; bytes(&v, sizeof v); return v; }
    std::string str() {
        auto n = get<uint64_t>();
        if (n > std::min(kMost, size - pos)) throw std::runtime_error(f.path + (n >> 24 ? " is damaged: impossible length of a text in its header" : " ends within its header: its download is not complete"));
        std::string s(n, 0); bytes(s.data(), n); return s;
    }
};

bool is_float_type(uint32_t t) { return t == 6 || t == 12; }
int64_t whole(double d) { return std::fabs(d) < 9e18 ? (int64_t)d : 0; }
void read_scalar(Reader& r, uint32_t t, int64_t& i, double& d) {
    switch (t) {
        case 0: case 7: i = r.get<uint8_t>(); break;
        case 1: i = r.get<int8_t>(); break;
        case 2: i = r.get<uint16_t>(); break;
        case 3: i = r.get<int16_t>(); break;
        case 4: i = r.get<uint32_t>(); break;
        case 5: i = r.get<int32_t>(); break;
        case 6: d = r.get<float>(); i = whole(d); return;
        case 10: i = (int64_t)r.get<uint64_t>(); break;
        case 11: i = r.get<int64_t>(); break;
        case 12: d = r.get<double>(); i = whole(d); return;
        default: throw std::runtime_error("bad GGUF value type");
    }
    d = (double)i;
}
// What a file is that does not begin like a GGUF file.
const char* other_kind(const GFile& f) {
    char b[16] = {}; f.read(b, std::min<uint64_t>(sizeof b, f.size), 0); const std::string s(b, sizeof b);
    if (!f.size) return " is empty: its download is not complete";
    if (s.substr(0, 4) == std::string(4, '\0')) return " begins with zeros: its download is not complete";
    if (s.rfind("version https://", 0) == 0) return " is only a reference to the real file (Git LFS): download the file itself";
    if (s[0] == '<') return " is a web page, not a model: the address it was downloaded from was not that of the file";
    if (s.rfind("MKPACK", 0) == 0) return " is converted already: it can be started as it is";
    if (s.substr(8, 2) == "{\"") return " is a safetensors file: only GGUF files can be converted";
    return " is not a GGUF file";
}
}  // namespace

std::vector<std::string> gguf_parts(const std::vector<std::string>& paths) {
    std::vector<std::string> all; auto add = [&](const std::string& p) { if (std::find(all.begin(), all.end(), p) == all.end()) all.push_back(p); };
    for (auto& p : paths) {
        constexpr size_t kTail = 20; int no = 0, count = 0, end = 0; const std::string tail = p.size() > kTail ? p.substr(p.size() - kTail) : "";
        if (std::sscanf(tail.c_str(), "-%5d-of-%5d.gguf%n", &no, &count, &end) != 2 || end != (int)kTail || no < 1 || no > count) { add(p); continue; }
        for (int k = 1; k <= count; k++) {
            char t[64]; std::snprintf(t, sizeof t, "-%05d-of-%05d.gguf", k, count); const std::string q = p.substr(0, p.size() - kTail) + t;
            if (q != p && (int)paths.size() >= count && !std::filesystem::exists(fs_path(q))) continue;  // it was named itself, under another name
            if (!std::filesystem::exists(fs_path(q))) throw std::runtime_error("the model consists of " + std::to_string(count) + " files, and " + q + " is not there");
            add(q);
        }
    }
    return all;
}

// A model may come as several files that follow each other, and with one more for its look-ahead layer alone. Which file is
// which is seen from what is in it, so they can be given in any order.
Gguf::Gguf(const std::vector<std::string>& paths) {
    for (auto& p : paths) {
        files.push_back(std::make_unique<File>()); File* f = files.back().get(); f->open(p);
        from.push_back({p, f->size(), [f](void* dst, size_t n, uint64_t off) { f->read_at(dst, n, off); }});
    }
    read_headers();
}
Gguf::Gguf(std::vector<GFile> given) : from(std::move(given)) { read_headers(); }
void Gguf::read_headers() {
    struct Part { std::map<std::string, GValue> kv; std::vector<GTensor> tensors; int rank; };
    std::vector<Part> all;
    for (auto& file : from) {
        Part part; const std::string& p = file.path; Reader r(file);
        if (r.size < 4 || r.get<uint32_t>() != 0x46554747) throw std::runtime_error(p + other_kind(file));
        auto ver = r.get<uint32_t>();
        if (ver < 2 || ver > 3) throw std::runtime_error("unsupported GGUF version");
        auto nt = r.get<uint64_t>(), nk = r.get<uint64_t>();
        for (uint64_t k = 0; k < nk; k++) {
            std::string key = r.str(); auto t = r.get<uint32_t>(); GValue v;
            if (t == 8) v.s = r.str();
            else if (t == 9) {
                auto et = r.get<uint32_t>(); auto n = r.get<uint64_t>();
                if (n > std::min(kMost, r.size)) throw std::runtime_error("bad array length in GGUF header");
                for (uint64_t e = 0; e < n; e++) {
                    if (et == 8) { v.as.push_back(r.str()); continue; }
                    int64_t i; double d; read_scalar(r, et, i, d);
                    if (is_float_type(et)) v.af.push_back(d); else v.ai.push_back(i);
                }
            } else read_scalar(r, t, v.i, v.f);
            part.kv.emplace(key, std::move(v));
        }
        auto& ts = part.tensors;
        for (uint64_t k = 0; k < nt; k++) {
            GTensor t; t.name = r.str(); t.file = int(&file - from.data());
            auto nd = r.get<uint32_t>();
            if (nd == 0 || nd > 4) throw std::runtime_error("bad tensor rank in GGUF header");
            for (uint32_t d = 0; d < nd; d++) t.ne.push_back(r.get<uint64_t>());
            t.type = r.get<uint32_t>(); t.offset = r.get<uint64_t>(); uint64_t weights = 1;  // each takes more than a bit
            for (uint64_t n : t.ne) { if (!n || n > r.size * 8 / weights) throw std::runtime_error("bad dimensions of tensor " + t.name); weights *= n; }
            if (t.ne[0] % gtype_info(t.type).block) throw std::runtime_error("bad dimensions of tensor " + t.name);
            if (nd == 4) while (t.ne.size() > 1 && t.ne.back() == 1) t.ne.pop_back();  // some programs write four dimensions for everything
            ts.push_back(std::move(t));
        }
        uint64_t al = part.kv.count("general.alignment") ? (uint64_t)part.kv["general.alignment"].i : 32;
        if (!al || al > (1 << 20)) throw std::runtime_error("bad alignment in GGUF header");
        const uint64_t base = align_up(r.pos, al), room = r.size - std::min(r.size, base);
        for (auto& t : ts) {
            if (t.offset > room || t.bytes() > room - t.offset) throw std::runtime_error(p + " is not complete (" + t.name + " lies behind its end): continue its download, or download it again");
            t.offset += base;
        }
        // What two files have in common comes from the earlier one: first those with the settings, last those with look-ahead layers
        // alone. The latter repeat the tables at both ends of the model, often with fewer bits.
        int first = 1 << 30, ahead = 1 << 30; for (auto& t : ts) if (t.name.rfind("blk.", 0) == 0) { const int l = std::atoi(t.name.c_str() + 4); first = std::min(first, l); if (t.name.find(".nextn.") != std::string::npos) ahead = std::min(ahead, l); }
        part.rank = ahead < 1 << 30 && first >= ahead ? 2 : !part.kv.count("tokenizer.ggml.tokens");
        all.push_back(std::move(part));
    }
    std::stable_sort(all.begin(), all.end(), [](const Part& a, const Part& b) { return a.rank < b.rank; });
    for (auto& part : all) {
        for (auto& [k, v] : part.kv) {
            auto [at, fresh] = kv.try_emplace(k, v); auto& w = at->second; if (fresh) continue;
            if (k.size() > 12 && k.ends_with(".block_count")) { if (v.i > w.i) w = v; }  // with the look-ahead layers
            else if (v.ai.size() > w.ai.size() || v.af.size() > w.af.size()) w = v;       // one value per layer
        }
        for (auto& t : part.tensors) if (tensors.try_emplace(t.name, t).second && part.rank == 2) extra++;
    }
}

const GTensor* Gguf::find(const std::string& n) const { auto i = tensors.find(n); return i == tensors.end() ? nullptr : &i->second; }
const GTensor& Gguf::get(const std::string& n) const {
    auto* t = find(n); if (!t) throw std::runtime_error("missing tensor " + n); return *t;
}
const GValue& Gguf::meta(const std::string& k) const {
    auto i = kv.find(k); if (i == kv.end()) throw std::runtime_error("missing metadata " + k); return i->second;
}
void Gguf::read_rows_f32(const GTensor& t, uint64_t r0, uint64_t n, float* out) const {
    uint64_t rb = t.row_bytes(); std::vector<uint8_t> raw(rb * n);
    from[t.file].read(raw.data(), raw.size(), t.offset + r0 * rb);
    for (uint64_t r = 0; r < n; r++) dequant_row(t.type, raw.data() + r * rb, out + r * t.ne[0], (int64_t)t.ne[0]);
}
std::vector<float> Gguf::read_f32(const GTensor& t) const {
    std::vector<float> v(t.ne[0] * t.rows()); read_rows_f32(t, 0, t.rows(), v.data()); return v;
}

float half_to_float(uint16_t h) {
    uint32_t s = uint32_t(h & 0x8000) << 16, e = (h >> 10) & 31, m = h & 1023, u;
    if (e == 0) { float v = std::ldexp((float)m, -24); return s ? -v : v; }
    u = s | (e == 31 ? 0x7f800000u : (e + 112) << 23) | (m << 13);
    float f; std::memcpy(&f, &u, 4); return f;
}
uint16_t float_to_half(float f) {
    uint32_t u; std::memcpy(&u, &f, 4);
    uint16_t s = (u >> 16) & 0x8000; float a = std::fabs(f);
    if (!(a < 65520.0f)) return s | (std::isnan(f) ? 0x7e00 : 0x7c00);
    if (a < 6.103515625e-05f) return s | (uint16_t)std::nearbyint(std::ldexp(a, 24));
    int e; float m = std::frexp(a, &e);
    int q = (int)std::nearbyint(std::ldexp(m, 11));
    if (q == 2048) { q = 1024; e++; }
    return s | uint16_t(((e + 14) << 10) + (q - 1024));
}

static uint16_t rd16(const uint8_t* p) { uint16_t v; std::memcpy(&v, p, 2); return v; }

int q3k_scale(const uint8_t* b, int k) { const uint8_t* s = b + 96; return (((s[k & 7] >> (k / 8 * 4)) & 15) | ((s[8 + (k & 3)] >> (k / 4 * 2)) & 3) << 4) - 32; }
int q3k_code(const uint8_t* b, int i) { const int h = i / 128, k = i % 128 / 32, l = i & 31; return ((b[32 + h * 32 + l] >> (2 * k)) & 3) - (((b[l] >> (4 * h + k)) & 1) ? 0 : 4); }
// The 2-bit codebook kinds, one block of 256: code = magnitude | 4 if negative; value = d / 8 * scale * kMagIQ2.
void iq2_codes(uint32_t type, const uint8_t* b, int* code, int* scale) {
    auto even = [](uint32_t s) { uint32_t p = s; p ^= p >> 4; p ^= p >> 2; p ^= p >> 1; return s | (p & 1) << 7; };  // the eighth sign makes their number even
    for (int w = 0; w < 32; w++) {
        uint32_t mags, signs; const int k = w / 4, l = w % 4;
        if (type == G_IQ2_XXS) { const uint8_t* q = b + 2 + 8 * k; uint32_t u; std::memcpy(&u, q + 4, 4); mags = kGridIQ2XXS[q[l]]; signs = even((u >> (7 * l)) & 127); scale[w / 2] = 2 * int(u >> 28) + 1; }
        else if (type == G_IQ2_XS) { const int q = rd16(b + 2 + 2 * w); mags = kGridIQ2XS[q & 511]; signs = even(q >> 9); scale[w / 2] = 2 * ((b[66 + k] >> (w / 2 % 2 * 4)) & 15) + 1; }
        else { mags = kGridIQ2S[b[2 + w] | ((b[66 + k] >> (2 * l)) & 3) << 8]; signs = b[34 + w]; scale[w / 2] = 2 * ((b[74 + k] >> (w / 2 % 2 * 4)) & 15) + 1; }
        for (int i = 0; i < 8; i++) code[w * 8 + i] = ((mags >> (2 * i)) & 3) | ((signs >> i) & 1) << 2;
    }
}

void dequant_row(uint32_t type, const uint8_t* b, float* y, int64_t n) {
    switch (type) {
    case G_F32: std::memcpy(y, b, n * 4); return;
    case G_F16: for (int64_t i = 0; i < n; i++) y[i] = half_to_float(rd16(b + 2 * i)); return;
    case G_BF16: for (int64_t i = 0; i < n; i++) { uint32_t u = uint32_t(rd16(b + 2 * i)) << 16; std::memcpy(y + i, &u, 4); } return;
    case G_Q8_0: for (; n > 0; n -= 32, b += 34, y += 32) {
        float d = half_to_float(rd16(b)); for (int i = 0; i < 32; i++) y[i] = d * (int8_t)b[2 + i]; } return;
    case G_IQ4_NL: for (; n > 0; n -= 32, b += 18, y += 32) {
        float d = half_to_float(rd16(b));
        for (int i = 0; i < 16; i++) { y[i] = d * kIQ4Values[b[2 + i] & 15]; y[i + 16] = d * kIQ4Values[b[2 + i] >> 4]; } } return;
    case G_Q4_0: for (; n > 0; n -= 32, b += 18, y += 32) {
        float d = half_to_float(rd16(b)); for (int i = 0; i < 16; i++) { y[i] = d * ((b[2 + i] & 15) - 8); y[i + 16] = d * ((b[2 + i] >> 4) - 8); } } return;
    case G_MXFP4: for (; n > 0; n -= 32, b += 17, y += 32) {  // an exponent, then sign, two bits of exponent and one of fraction for each: 0 to 6 in steps, all kept twice as large here
        static constexpr float value[8] = {0, 1, 2, 3, 4, 6, 8, 12}; const float d = std::ldexp(1.0f, b[0] - 128);
        for (int i = 0; i < 32; i++) { const int c = b[1 + i % 16] >> (i / 16 * 4) & 15; y[i] = d * (c & 8 ? -value[c & 7] : value[c]); } } return;
    case G_Q5_0: for (; n > 0; n -= 32, b += 22, y += 32) {
        float d = half_to_float(rd16(b)); uint32_t h; std::memcpy(&h, b + 2, 4);
        for (int i = 0; i < 32; i++) y[i] = d * (int(((b[6 + (i & 15)] >> (i / 16 * 4)) & 15) | ((h >> i) & 1) << 4) - 16); } return;
    case G_Q5_1: for (; n > 0; n -= 32, b += 24, y += 32) {  // only for tables of which rows are taken
        const float d = half_to_float(rd16(b)), least = half_to_float(rd16(b + 2)); uint32_t h; std::memcpy(&h, b + 4, 4);
        for (int i = 0; i < 32; i++) y[i] = d * int(((b[8 + (i & 15)] >> (i / 16 * 4)) & 15) | ((h >> i) & 1) << 4) + least; } return;
    case G_Q3_K: for (; n > 0; n -= 256, b += 110, y += 256) {
        float d = half_to_float(rd16(b + 108));
        for (int i = 0; i < 256; i++) y[i] = d * q3k_scale(b, i / 16) * q3k_code(b, i); } return;
    case G_Q4_K: case G_Q5_K: {
        const bool five = type == G_Q5_K;
        for (; n > 0; n -= 256, b += five ? 176 : 144, y += 256) {
            float d = half_to_float(rd16(b)), dm = half_to_float(rd16(b + 2));
            const uint8_t* s = b + 4; const uint8_t* qh = b + 16; const uint8_t* q = b + (five ? 48 : 16);
            for (int k = 0; k < 8; k++) {
                int sc = k < 4 ? s[k] & 63 : (s[k + 4] & 15) | ((s[k - 4] >> 6) << 4);
                int m = k < 4 ? s[k + 4] & 63 : (s[k + 4] >> 4) | ((s[k] >> 6) << 4);
                for (int i = 0; i < 32; i++) {
                    int v = (q[(k / 2) * 32 + i] >> (4 * (k & 1))) & 15;
                    if (five) v |= ((qh[i] >> k) & 1) << 4;
                    y[k * 32 + i] = d * sc * v - dm * m;
                }
            }
        } return; }
    case G_Q6_K: for (; n > 0; n -= 256, b += 210, y += 256) {
        const uint8_t* qh = b + 128; const int8_t* s = (const int8_t*)b + 192; float d = half_to_float(rd16(b + 208));
        for (int i = 0; i < 256; i++) {
            int blk = i / 128, j = i % 128;
            int v = ((b[blk * 64 + j % 64] >> (j / 64 * 4)) & 15) | (((qh[blk * 32 + j % 32] >> (j / 32 * 2)) & 3) << 4);
            y[i] = d * s[i / 16] * (v - 32);
        } } return;
    case G_IQ2_XXS: case G_IQ2_XS: case G_IQ2_S: for (const int step = gtype_info(type).bytes; n > 0; n -= 256, b += step, y += 256) {
        const float d = half_to_float(rd16(b)) * 0.125f; int code[256], scale[16]; iq2_codes(type, b, code, scale);
        for (int i = 0; i < 256; i++) y[i] = d * scale[i / 16] * ((code[i] & 4 ? -1 : 1) * kMagIQ2[code[i] & 3]);
        } return;
    case G_Q2_K: for (; n > 0; n -= 256, b += 84, y += 256) {
        const float d = half_to_float(rd16(b + 80)), dm = half_to_float(rd16(b + 82));
        for (int i = 0; i < 256; i++) y[i] = d * (b[i / 16] & 15) * ((b[16 + i / 128 * 32 + i % 32] >> (i % 128 / 32 * 2)) & 3) - dm * (b[i / 16] >> 4);
        } return;
    case G_IQ3_XXS: for (; n > 0; n -= 256, b += 98, y += 256) {
        float d = half_to_float(rd16(b));
        for (int k = 0; k < 8; k++) {
            uint32_t u; std::memcpy(&u, b + 66 + 4 * k, 4);
            float s = d * (0.5f + (u >> 28)) * 0.5f;
            for (int g = 0; g < 4; g++) {
                uint32_t sg = (u >> (7 * g)) & 127, par = sg; par ^= par >> 4; par ^= par >> 2; par ^= par >> 1; sg |= (par & 1) << 7;
                for (int j = 0; j < 8; j++) {
                    int code = (kGridIQ3XXS[b[2 + k * 8 + g * 2 + j / 4]] >> (3 * (j & 3))) & 7;
                    float v = s * kMagIQ3XXS[code]; y[k * 32 + g * 8 + j] = (sg >> j) & 1 ? -v : v;
                }
            }
        } } return;
    case G_IQ3_S: for (; n > 0; n -= 256, b += 110, y += 256) {
        float d = half_to_float(rd16(b));
        const uint8_t *q = b + 2, *qh = b + 66, *sg = b + 74, *sc = b + 106;
        for (int k = 0; k < 8; k++) {
            float s = d * (1 + 2 * ((sc[k / 2] >> (4 * (k & 1))) & 15));
            for (int j = 0; j < 32; j++) {
                int gi = k * 8 + j / 4, idx = q[gi] | (((qh[gi / 8] >> (gi & 7)) & 1) << 8);
                float v = s * kMagIQ3S[(kGridIQ3S[idx] >> (3 * (j & 3))) & 7];
                y[k * 32 + j] = (sg[k * 4 + j / 8] >> (j & 7)) & 1 ? -v : v;
            }
        } } return;
    case G_IQ4_XS: for (; n > 0; n -= 256, b += 136, y += 256) {
        float d = half_to_float(rd16(b)); int sh = rd16(b + 2);
        for (int k = 0; k < 8; k++) {
            int ls = ((b[4 + k / 2] >> (4 * (k & 1))) & 15) | (((sh >> (2 * k)) & 3) << 4);
            for (int j = 0; j < 32; j++) y[k * 32 + j] = d * (ls - 32) * kIQ4Values[(b[8 + k * 16 + (j % 16)] >> (j / 16 * 4)) & 15];
        } } return;
    }
    throw std::runtime_error("cannot decode this tensor type");
}

}  // namespace mk
