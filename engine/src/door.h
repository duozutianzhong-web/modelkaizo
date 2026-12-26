// Whose conversations a browser gets to see. Everybody has a secret; that of the person whose PC this is lies in his profile. One-time
// codes hand on what cannot be asked for: a secret, or the conversations from before there were secrets.
#pragma once
#include <cstdint>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "crypt.h"

namespace mk {

bool read_secret(const std::string& hex, Secret& out);  // 64 small hexadecimal digits, as browsers send it. All zero is none: that would be a slip, not somebody

bool saved_secret(const std::string& from, Secret& out);    // the same out of what the page saves; from: that file, or its text

class Door {
public:
    enum Kind { Own, Old, Passed };  // what a code gives: the secret in the profile, the old conversations, the secret of who had it made
    static constexpr int kSeconds = 3600, kTries = 10;  // a code is over after an hour, and after so many wrong ones from this PC
    static constexpr size_t kCodes = 1000;  // that wait at once
    static std::string profile();    // the folder for what is only this user's business
    static int64_t clock();          // seconds since 1970

    // alone: takes the secret out of `folder`, or puts one there. Otherwise there is none, and nobody can get it.
    Door(const std::string& folder, bool alone);
    // One that lies in the folder, locked, and is made up when there is none.
    static Secret kept(const std::string& folder, const char* name, const std::string& trouble, const std::string& loss);
    const Secret* own() const { return own_ ? &*own_ : nullptr; }
    bool is_own(const Secret& s) const { return own_ && same(own_->b, s.b, sizeof s.b); }
    std::string code(Kind k, const Secret* passed = nullptr, int64_t now = clock());
    // The same for a program that runs already: the code's hash waits in the folder, where only this user can put it.
    static std::string leave(const std::string& folder, Kind k, int64_t now = clock());
    struct Entry { Kind kind; Secret secret; };  // secret: not with Old
    // A code works once. relayed: the request came from outside; then the secret in the profile stays here, whoever asks.
    std::optional<Entry> enter(const std::string& code, bool relayed, int64_t now = clock());

private:
    struct Open { Hash hash; Kind kind; int64_t until; Secret secret; std::string file; };  // file: where it waits, if it does
    std::vector<Open> waiting(int64_t now);
    std::string folder_; std::optional<Secret> own_;
    std::mutex m_; std::vector<Open> open_; std::map<Hash, int> wrong_;
};

}  // namespace mk
