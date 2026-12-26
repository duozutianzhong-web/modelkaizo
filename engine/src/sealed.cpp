#include "sealed.h"

#include <algorithm>
#include <cstring>

namespace mk {
namespace {
constexpr char kMark[] = "MKseal1\n"; constexpr size_t kHead = 8 + 32, kPiece = size_t(1) << 20;
std::string label_of(const std::string& path, const Vault& v) { return v.label(path.substr(path.find_last_of("/\\") + 1)); }
std::unique_ptr<Gcm> gcm_for(const Vault& v, const uint8_t* salt) { const Secret k = v.of("files"); Secret s; hkdf(salt, 32, k.b, 32, "file", s.b, 32); return std::make_unique<Gcm>(s); }
struct Nonce { uint8_t b[Gcm::kNonce] = {}; Nonce(uint64_t number, bool last) { for (int i = 0; i < 8; i++) b[i] = uint8_t(number >> 8 * i); b[8] = last; } };
}  // namespace

std::string Vault::label(const std::string& file) const { return std::to_string(chat.size()) + ":" + chat + "/" + file; }

SealedOut::SealedOut(const std::string& path, const Vault& v) : path_(path), label_(label_of(path, v)), buf_(kPiece + Gcm::kTag) {
    uint8_t h[kHead]; std::memcpy(h, kMark, 8); random_bytes(h + 8, 32); gcm_ = gcm_for(v, h + 8); f_.create(path + ".tmp"); at_ = kHead;
    try { f_.write_at(h, kHead, 0); } catch (...) { drop(); throw; }
}
SealedOut::~SealedOut() { wipe(buf_.data(), buf_.size()); if (!whole_) drop(); }
void SealedOut::drop() { f_.close(); std::error_code ec; std::filesystem::remove(fs_path(path_ + ".tmp"), ec); }
void SealedOut::piece(bool last) {
    gcm_->seal(Nonce(number_++, last).b, label_.data(), label_.size(), buf_.data(), used_, buf_.data(), &buf_[used_]);
    f_.write_at(buf_.data(), used_ + Gcm::kTag, at_); at_ += used_ + Gcm::kTag; used_ = 0;
}
void SealedOut::put(const void* p, size_t n) {
    for (auto* b = (const uint8_t*)p; n;) { if (used_ == kPiece) piece(false); const size_t k = std::min(n, kPiece - used_); std::memcpy(&buf_[used_], b, k); used_ += k; b += k; n -= k; }
}
void SealedOut::done(bool safe) { piece(true); if (safe) f_.sync(); f_.close(); if (safe) replace_file(path_ + ".tmp", path_); else std::filesystem::rename(fs_path(path_ + ".tmp"), fs_path(path_)); whole_ = true; }

SealedIn::SealedIn(const std::string& path, const Vault& v) : path_(path), label_(label_of(path, v)) {
    f_.open(path); const uint64_t n = f_.size(), whole = kPiece + Gcm::kTag; uint8_t h[kHead]; if (n < kHead + Gcm::kTag) throw Locked(path);
    f_.read_at(h, kHead, 0); if (std::memcmp(h, kMark, 8)) throw Locked(path);
    const uint64_t body = n - kHead, pieces = (body + whole - 1) / whole; if (body < pieces * Gcm::kTag) throw Locked(path);
    gcm_ = gcm_for(v, h + 8); at_ = kHead; left_ = body - pieces * Gcm::kTag; buf_.resize((size_t)std::min(body, whole)); piece();
}
void SealedIn::piece() {
    const uint64_t size = f_.size(), rest = size > at_ ? size - at_ : 0; if (rest < Gcm::kTag) throw Locked(path_);
    const size_t n = (size_t)std::min<uint64_t>(rest, buf_.size()); f_.read_at(buf_.data(), n, at_); at_ += n; have_ = n - Gcm::kTag; used_ = 0;
    if (!gcm_->open(Nonce(number_++, n == rest).b, label_.data(), label_.size(), buf_.data(), have_, buf_.data(), &buf_[have_]) || (!have_ && left_)) throw Locked(path_);
}
void SealedIn::get(void* p, size_t n) {
    if (n > left_) throw Locked(path_);
    for (auto* b = (uint8_t*)p; n;) { if (used_ == have_) piece(); const size_t k = std::min(n, have_ - used_); std::memcpy(b, &buf_[used_], k); used_ += k; left_ -= k; b += k; n -= k; }
}

void reseal(const std::string& from, const Vault& a, const std::string& to, const Vault& b, bool safe) {
    SealedIn i(from, a); SealedOut o(to, b); std::vector<uint8_t> v(65536); while (i.left()) { const size_t k = (size_t)std::min<uint64_t>(v.size(), i.left()); i.get(v.data(), k); o.put(v.data(), k); } o.done(safe);
}
void seal_plain(const std::string& from, const std::string& to, const Vault& v) {
    File f; f.open(from); const uint64_t n = f.size(); std::vector<uint8_t> a(65536), b(a.size());
    { SealedOut o(to, v); for (uint64_t at = 0; at < n; at += a.size()) { const size_t k = (size_t)std::min<uint64_t>(a.size(), n - at); f.read_at(a.data(), k, at); o.put(a.data(), k); } o.done(); }
    SealedIn i(to, v); bool ok = i.left() == n;
    for (uint64_t at = 0; ok && at < n; at += a.size()) { const size_t k = (size_t)std::min<uint64_t>(a.size(), n - at); f.read_at(a.data(), k, at); i.get(b.data(), k); ok = !std::memcmp(a.data(), b.data(), k); }
    if (!ok) throw FileError(to + ": is not what was written");
}
void write_sealed(const std::string& path, const Vault& v, std::string_view data, std::string_view more, bool safe) { SealedOut o(path, v); o.put(data.data(), data.size()); o.put(more.data(), more.size()); o.done(safe); }
std::string read_sealed(const std::string& path, const Vault& v) { SealedIn i(path, v); std::string s((size_t)i.left(), 0); i.get(s.data(), s.size()); return s; }

bool Units::empty(const void* p, size_t n) { auto* b = (const uint8_t*)p; return !b[0] && !std::memcmp(b, b + 1, n - 1); }
void copy_units(const std::string& in, const Units* from, const std::string& out, const Units& to, size_t unit) {
    File a, b; a.open(in); b.create(out); const uint64_t n = a.size() / unit; const size_t most = std::max<size_t>(1, 65536 / unit); std::vector<uint8_t> v(most * unit);
    for (uint64_t at = 0; at < n; at += most) {
        const size_t k = (size_t)std::min<uint64_t>(most, n - at); a.read_at(v.data(), k * unit, at * unit); if (at + k < n && Units::empty(v.data(), k * unit)) continue;
        for (size_t i = 0; i < k; i++) if (uint8_t* p = &v[i * unit]; !Units::empty(p, unit)) { if (from) from->open(at + i, p, unit); to.seal(at + i, p, p, unit); }
        b.write_at(v.data(), k * unit, at * unit);
    }
    b.sync();
}
bool same_units(const std::string& plain, const std::string& sealed, const Units& u, size_t unit) {
    File a, b; a.open(plain); b.open(sealed); const uint64_t n = a.size() / unit; if (b.size() != n * unit) return false;
    const size_t most = std::max<size_t>(1, 65536 / unit); std::vector<uint8_t> v(most * unit), w(most * unit);
    for (uint64_t at = 0; at < n; at += most) {
        const size_t k = (size_t)std::min<uint64_t>(most, n - at); a.read_at(v.data(), k * unit, at * unit); b.read_at(w.data(), k * unit, at * unit);
        for (size_t i = 0; i < k; i++) u.open(at + i, &w[i * unit], unit);
        if (std::memcmp(v.data(), w.data(), k * unit)) return false;
    }
    return true;
}

}  // namespace mk
