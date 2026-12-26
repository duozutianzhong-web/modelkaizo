// What a conversation leaves on disk. Nobody reads it without the secret of the one it belongs to, nor changes it unnoticed, with one
// exception: attention memory (Units) has no seals. Damage there becomes noise, which its checksums tell (short_sum), but not if all of
// it is put back as it was before: then older memory can spoil an answer without a word. It cannot be made to say something chosen.
#pragma once
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "crypt.h"
#include "platform.h"

namespace mk {

// What opens the files of one conversation. One made from nothing is nobody's: everybody has its key. It is for files that say nothing about anyone.
struct Vault {
    Secret key{}; std::string chat;
    Vault() = default;
    Vault(const Secret& owner, const std::string& id) : key(chat_key(owner, id, "")), chat(id) {}
    Secret of(const std::string& purpose) const { return chat_key(key, chat, purpose); }
    std::string label(const std::string& file) const;  // goes into every seal, so that no file can stand in for another one: the conversation and its name
};
struct Owner { Secret secret; std::string id; Owner(const Secret& s) : secret(s), id(owner_id(s)) {} };  // somebody, and the name of the folder with all that is his
struct Locked : FileError { explicit Locked(const std::string& file) : FileError(file + ": cannot be decrypted. It is damaged, or its key is another one", "保存したファイルの暗号を解けません。ファイルが壊れているか、鍵が違います") {} };

// A file that is written from its beginning to its end. A mark that tells the form, 32 random bytes, from which with the key of the
// conversation comes one for this file as it was written this time, and pieces of 1 MB, each with its seal. Its number and whether it
// is the last one are the nonce, so none can be missing, moved or cut off.
class SealedOut {
public:
    SealedOut(const std::string& path, const Vault& v);  // writes to path.tmp
    ~SealedOut();                                        // without done(), or if that fails, nothing remains, and what was at `path` is as it was
    void put(const void* p, size_t n);
    void done(bool safe = true);                         // puts it in its place; safe: returns once it is there whatever happens. Else a power cut can leave a damaged one
private:
    void piece(bool last); void drop();
    std::string path_, label_; File f_; uint64_t at_ = 0, number_ = 0; std::unique_ptr<Gcm> gcm_; std::vector<uint8_t> buf_; size_t used_ = 0; bool whole_ = false;
};
class SealedIn {
public:
    SealedIn(const std::string& path, const Vault& v);
    ~SealedIn() { wipe(buf_.data(), buf_.size()); }
    void get(void* p, size_t n);  // throws Locked if it cannot be trusted or ends before
    uint64_t left() const { return left_; }
private:
    void piece();
    std::string path_, label_; File f_; uint64_t at_ = 0, number_ = 0, left_ = 0; std::unique_ptr<Gcm> gcm_; std::vector<uint8_t> buf_; size_t used_ = 0, have_ = 0;
};
void reseal(const std::string& from, const Vault& a, const std::string& to, const Vault& b, bool safe = true);  // the same file for another conversation
void seal_plain(const std::string& from, const std::string& to, const Vault& v);         // and one that was not encrypted; returns once it has been read back and compared
void write_sealed(const std::string& path, const Vault& v, std::string_view data, std::string_view more = {}, bool safe = true);  // more: what follows data
std::string read_sealed(const std::string& path, const Vault& v);

// A file that is written in place, in units of one size with a number each. What was never written is a gap: zeros, before and after.
class Units {
public:
    Units(const Vault& v, const std::string& purpose) : x_(v.of(purpose), v.of(purpose + " tweak")) {}
    void seal(uint64_t unit, const void* in, void* out, size_t n) const { x_.seal(unit, in, out, n); }
    void open(uint64_t unit, void* p, size_t n) const { if (!empty(p, n)) x_.open(unit, p, p, n); }
    static bool empty(const void* p, size_t n);
private:
    Xts x_;
};
struct Memory { std::string end; size_t unit; };  // a file of attention memory: how its name ends, which also tells its key
// Copies one for another conversation; without `from` it is a plain one. The gaps take no room in the copy either.
void copy_units(const std::string& in, const Units* from, const std::string& out, const Units& to, size_t unit);
bool same_units(const std::string& plain, const std::string& sealed, const Units& u, size_t unit);

}  // namespace mk
