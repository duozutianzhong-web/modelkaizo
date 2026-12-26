// The secret in the profile, and codes: once, for an hour, few wrong ones, and nothing for those who come from outside.
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "door.h"
#include "platform.h"

using namespace mk;
namespace fs = std::filesystem;
static int bad = 0;
static void check(bool ok, const char* what) { std::printf("%s %s\n", ok ? "ok  " : "FAIL", what); bad += !ok; }
static bool is(const Secret& a, const Secret& b) { return same(a.b, b.b, sizeof a.b); }

int main() {
    start_program(); uint8_t r[8]; random_bytes(r, sizeof r); const fs::path dir = fs::temp_directory_path() / fs_path("mk 鍵 " + hex(r, sizeof r)); const std::string d = utf8(dir / "a");
    const auto files = [&] { int n = 0; for (auto& e : fs::directory_iterator(fs_path(d))) n += utf8(e.path().filename()) != "secret"; return n; };
    Secret s; const std::string text = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
    check(read_secret(text, s) && hex(s.b, 32) == text, "a secret as text"); bool none = true; for (const std::string& x : {std::string(), text.substr(1), text + "0", text.substr(1) + "g", text.substr(1) + "A", text.substr(1) + " ", text.substr(1) + std::string(1, '\0'), std::string(64, '0')}) none = none && !read_secret(x, s);
    check(none, "and what is none");

    Door one(d, true), two(d, true), other(utf8(dir / "b"), true), shared(d, false);
    check(one.own() && two.own() && is(*one.own(), *two.own()) && !is(*one.own(), *other.own()), "the secret in the profile stays, and everybody has another"); check(!shared.own() && !shared.is_own(*one.own()), "a shared door has none");
    { std::ifstream f(dir / "a" / "secret", std::ios::binary); std::stringstream b; b << f.rdbuf(); 
#ifdef _WIN32
      check(b.str().find(std::string((const char*)one.own()->b, 32)) == std::string::npos && b.str().find(hex(one.own()->b, 32)) == std::string::npos, "it is locked on the disk");
#else
      check(b.str() == hex(one.own()->b, 32) + "\n" && (fs::status(dir / "a" / "secret").permissions() & fs::perms(077)) == fs::perms::none && (fs::status(dir / "a").permissions() & fs::perms(077)) == fs::perms::none, "nobody else can read it");
#endif
    }
    const int64_t t = 1000000; Secret he; random_bytes(he.b, 32); const auto enter = [&](Door& door, const std::string& c, int64_t at, bool relayed = false) { return door.enter(c, relayed, at); };
    std::string c = one.code(Door::Own, nullptr, t); auto e = enter(one, c, t + 5); check(e && e->kind == Door::Own && is(e->secret, *one.own()), "a code for the own secret"); check(!enter(one, c, t + 5), "works once");
    c = one.code(Door::Own, nullptr, t); check(!enter(one, c, t + 5, true), "not from outside"); check(enter(one, c, t + 5).has_value(), "but still here"); check(!enter(two, one.code(Door::Own, nullptr, t), t), "another program does not know it");
    c = one.code(Door::Own, nullptr, t); check(!enter(one, c, t + Door::kSeconds), "over after an hour"); c = one.code(Door::Own, nullptr, t); check(enter(one, c, t + Door::kSeconds - 1).has_value(), "not before");
    c = one.code(Door::Passed, &he, t); e = enter(one, c, t, true); check(e && e->kind == Door::Passed && is(e->secret, he), "a person's secret for another device, from outside too"); c = one.code(Door::Passed, one.own(), t); check(!enter(one, c, t, true) && enter(one, c, t), "unless it is that of this PC");
    c = one.code(Door::Passed, &he, t); const std::string later = one.code(Door::Passed, &he, t); check(!enter(one, c, t) && enter(one, later, t), "only the latest of a person counts");
    c = one.code(Door::Own, nullptr, t); std::string odd = c; for (char& x : odd) x = (char)std::toupper((unsigned char)x); check(enter(one, " " + odd + " ", t).has_value(), "large letters and spaces do no harm");
    c = one.code(Door::Own, nullptr, t); for (int i = 1; i < Door::kTries; i++) enter(one, "wrong" + std::to_string(i), t); check(enter(one, c, t).has_value(), "some wrong ones are forgiven");
    c = one.code(Door::Own, nullptr, t); for (int i = 0; i < Door::kTries; i++) enter(one, "", t); check(!enter(one, c, t), "more are not");
    c = one.code(Door::Passed, &he, t); const std::string left = Door::leave(d, Door::Old, t); for (int i = 0; i < 3 * Door::kTries; i++) enter(one, "x", t, true); check(enter(one, c, t, true) && enter(one, left, t, true) && !files(), "wrong ones from outside do not spoil those of others");

    {   // Anybody can make up secrets and ask for codes.
        const std::string link = one.code(Door::Own, nullptr, t), mine = one.code(Door::Passed, one.own(), t), oldest = one.code(Door::Passed, &he, t); std::string last; bool all = true;
        for (size_t i = 0; i < Door::kCodes + 9; i++) { Secret x{}; x.b[0] = 1; x.b[1] = uint8_t(i); x.b[2] = uint8_t(i >> 8); last = one.code(Door::Passed, &x, t); all = all && !last.empty(); }
        const std::string now = one.code(Door::Passed, &he, t); check(all && !enter(one, oldest, t) && enter(one, last, t) && enter(one, now, t), "many codes do not keep new ones from being made"); check(enter(one, link, t) && enter(one, mine, t), "nor do they end those of the person whose PC it is");
    }
    c = Door::leave(d, Door::Old, t); check(files() == 1, "a code left for a program that runs"); { std::string all; for (auto& f : fs::directory_iterator(fs_path(d))) { std::ifstream in(f.path()); std::stringstream b; b << in.rdbuf(); all += utf8(f.path().filename()) + b.str(); } check(all.find(c) == std::string::npos, "it is not to be read there"); }
    e = enter(shared, c, t + 9, true); check(e && e->kind == Door::Old && !files(), "a shared one takes it, from outside too"); check(!enter(shared, c, t + 9) && !enter(one, c, t + 9), "once");
    c = Door::leave(d, Door::Own, t); check(!enter(shared, c, t) && !enter(one, c, t, true), "the own secret only from one that has it, and not outside"); e = enter(one, c, t); check(e && is(e->secret, *one.own()) && !files(), "there it is");
    c = Door::leave(d, Door::Old, t); check(!enter(one, c, t + Door::kSeconds) && !files(), "it is over after an hour, too"); c = Door::leave(d, Door::Old, t); for (int i = 0; i < Door::kTries; i++) enter(one, "x", t); check(!enter(one, c, t) && !files(), "and after wrong ones");

    { std::ofstream f(dir / "a" / "secret", std::ios::binary); f << "damaged"; } bool said = false; try { Door again(d, true); } catch (const std::runtime_error& x) { said = std::string(x.what()).find("読めません") != std::string::npos; }
    std::ifstream f(dir / "a" / "secret"); std::string is_now; std::getline(f, is_now); check(said && is_now == "damaged", "a damaged file is said and not written over"); f.close();
    std::error_code ec; fs::remove_all(dir, ec); std::printf(bad ? "%d FAILED\n" : "all passed\n", bad); return bad != 0;
}
