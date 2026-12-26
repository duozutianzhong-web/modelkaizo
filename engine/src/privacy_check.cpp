// What `selftest` does to find out whether conversations stay with the person they belong to.
#include <algorithm>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <sstream>
#include <thread>

#include "chat.h"

namespace fs = std::filesystem;
namespace mk {
namespace {
std::string bytes_of(const fs::path& p) { std::ifstream f(p, std::ios::binary); std::stringstream s; s << f.rdbuf(); return s.str(); }
void put_bytes(const std::string& p, const std::string& b) { std::ofstream f(fs_path(p), std::ios::binary); f.write(b.data(), (std::streamsize)b.size()); }
std::string ints(const std::vector<int>& v) { return std::string((const char*)v.data(), v.size() * 4); }
// All that lies in a folder. The clean-up of a running chat may take something away meanwhile; then it is looked through once more.
std::vector<fs::path> below(const std::string& dir) {
    for (int i = 0;; i++) try { std::vector<fs::path> r; for (auto& e : fs::recursive_directory_iterator(fs_path(dir))) r.push_back(e.path()); return r; }
        catch (const fs::filesystem_error&) { if (i == 50) throw; std::this_thread::sleep_for(std::chrono::milliseconds(20)); }
}
// How many of `what` are somewhere in the files of a folder, or in their names.
int found(const std::string& dir, const std::vector<std::string>& what) {
    std::string all; for (auto& p : below(dir)) { all += "\n" + utf8(p.filename()) + "\n"; std::error_code ec; if (fs::is_regular_file(p, ec)) all += bytes_of(p); }
    return (int)std::count_if(what.begin(), what.end(), [&](auto& w) { return all.find(w) != std::string::npos; });
}
// The conversation in the form from before it was encrypted.
void make_plain(const Model& m, const std::string& from, const Vault& v, const std::string& to) {
    fs::create_directories(fs_path(to + "/files")); const auto memory = m.memory_files();
    for (auto& e : below(from)) if (fs::is_regular_file(e)) {
        const std::string n = utf8(fs::relative(e, fs_path(from)).generic_u8string()), p = utf8(e); if (n == "tokens") continue;
        const auto x = std::find_if(memory.begin(), memory.end(), [&](auto& y) { return n == "memory" + y.end; }); if (x == memory.end()) { put_bytes(to + "/" + n, read_sealed(p, v)); continue; }
        std::string b = bytes_of(e); const Units u(v, x->end); for (size_t i = 0; (i + 1) * x->unit <= b.size(); i++) u.open(i, &b[i * x->unit], x->unit);
        put_bytes(to + "/" + n, b);
    }
    std::string log; uint64_t h = m.ws->mark(); for (auto& t : TurnLog(from + "/tokens", h, v).read()) {
        std::vector<int> r{(int)t.from, (int)t.tokens.size(), (int)t.notes.size()}; r.insert(r.end(), t.tokens.begin(), t.tokens.end()); r.insert(r.end(), t.notes.begin(), t.notes.end());
        for (int x : r) h = (h ^ uint32_t(x)) * 1099511628211ull;
        r.push_back(int(uint32_t(h))); r.push_back(int(uint32_t(h >> 32))); log += ints(r);
    }
    put_bytes(to + "/tokens", log);
}
template <class F> std::string trouble(F&& f) { try { f(); return ""; } catch (const std::exception& e) { return e.what(); } }
}  // namespace

void check_privacy(Model& m, const std::string& dir, const std::vector<int>& ids, bool people, const std::function<void(const char*, bool)>& check) {
    Secret anna, bert; for (int i = 0; i < 32; i++) { anna.b[i] = uint8_t(i + 1); bert.b[i] = uint8_t(200 - i); }
    std::error_code ec; const std::string one = dir + "/people", two = dir + "/adopted"; for (auto& d : {one, two}) fs::remove_all(fs_path(d), ec);
    std::mt19937 rng(5); std::vector<float> lg(m.vocab_out()); const Vault v(anna, "1-1"), other(anna, "1-2"), stranger(bert, "1-1");
    auto windows = [](const std::vector<int>& t) { std::vector<std::string> r; for (size_t i = 0; i + 4 <= t.size(); i += 4) r.push_back(ints({t.begin() + i, t.begin() + i + 4})); return r; };
    {   // The files of a model alone.
        fs::create_directories(fs_path(one)); const std::string at = one + "/m", file = one + "/state-1"; const int n = std::min<int>((int)ids.size(), 200); auto s = m.new_state(at, v); m.forward(*s, ids.data(), n, lg.data(), 1); m.accept(*s, n); m.save(*s, file, v); s.reset();
        check("no tokens in the files of a state", !found(one, windows({ids.begin(), ids.begin() + n})));
        bool ok = true; auto refused = [&](const Vault& key) { auto r = m.new_state(at, key); return trouble([&] { m.load(*r, file, key); }).find("cannot be decrypted") != std::string::npos; };
        check("another key, or another conversation, does not open it", refused(stranger) && refused(other) && refused(Vault()) && !refused(v));
        const std::string whole = bytes_of(fs_path(file)); for (int i = 0; i < 60; i++) { std::string b = whole; const size_t k = i < 10 ? size_t(i) * 8 : rng() % b.size(); if (i % 3 == 2) b.resize(k); else b[k] = char(b[k] ^ 1 << rng() % 8); put_bytes(file, b); ok &= refused(v); }
        put_bytes(file, whole + '\0'); ok &= refused(v); fs::rename(fs_path(file), fs_path(one + "/state-2")); auto r = m.new_state(at, v); ok &= !trouble([&] { m.load(*r, one + "/state-2", v); }).empty(); r.reset();
        check("a damaged, longer, shorter or renamed one is refused", ok); fs::rename(fs_path(one + "/state-2"), fs_path(file)); put_bytes(file, whole);
        // Attention memory has no seals. Whatever happens to it must be noticed before anything is made of it.
        const int next = ids[0], V = m.vocab_out(); std::vector<float> want(V); int hits = 0, unnoticed = 0; auto go_on = [&](std::vector<float>& to, const std::function<void()>& meanwhile = {}) { auto x = m.new_state(at, v); m.load(*x, file, v); if (meanwhile) meanwhile(); m.forward(*x, &next, 1, to.data(), 1); }; go_on(want);
        auto look = [&](const std::function<void()>& meanwhile = {}) { const bool told = !trouble([&] { go_on(lg, meanwhile); }).empty(); hits += told; unnoticed += !told && std::memcmp(lg.data(), want.data(), size_t(V) * 4); };
        for (auto& x : m.memory_files()) {
            const std::string f = at + x.end, all = bytes_of(fs_path(f)); std::vector<size_t> used; for (size_t k = 0; k + 16 <= all.size(); k += 16) if (!Units::empty(&all[k], 16)) used.push_back(k);
            for (int i = 0; i < 60; i++) {
                std::string b = all; const size_t k = used[i == 0 ? 0 : i == 1 ? used.size() - 1 : rng() % used.size()], unit = k / x.unit * x.unit, n = std::min(x.unit, b.size() - unit);
                if (i % 6 < 2) b[k + rng() % 16] ^= char(1 << rng() % 8); else if (i % 6 == 2) std::memset(&b[unit], 0xff, n); else if (i % 6 == 3) std::memset(&b[unit], 0, n); else if (i % 6 == 4) b.replace(unit, n, all, used[rng() % used.size()] / x.unit * x.unit, n); else b.resize(k);
                put_bytes(f, b); look();
            }
            put_bytes(f, all); look([&] { fs::resize_file(fs_path(f), all.size() / 2); }); put_bytes(f, all);
        }
        std::printf("  damaged attention memory: %d times told, %d times not\n", hits, unnoticed); check("damaged attention memory is never computed with", !unnoticed && (hits || m.memory_files().empty())); fs::remove_all(fs_path(one));
    }
    if (!people) return;
    struct Open { ChatEngine e; std::thread t; Open(Model& m, const std::string& d, double every = 86400) : e(m, d, WebSearch("")), t([this, every] { e.clean_every = every; e.work(); }) {} ~Open() { e.end(); t.join(); } };
    auto ask = [&](ChatEngine& e, const Secret& who, const char* id, const std::string& text, Json files = Json::array()) {
        const auto a = e.ask(who, Json::object({{"chat", id}, {"new", true}, {"text", text}, {"files", files}, {"options", Json::object({{"temperature", 0}, {"max_tokens", 24}})}}));
        std::string last; a->follow([&](const std::string& l) { const size_t p = l.size() < 3 ? l.npos : l.rfind("\n\n", l.size() - 3); last = p == l.npos ? l : l.substr(p + 2); return true; }); e.remove(who, "9-9");  // which waits until all is stored
        return last;
    };
    const std::string home = one + "/" + owner_id(anna), at = home + "/1-1", word = "Zebrafink", rule = "Immer mit Umlauten", name = "Steuerbescheid.txt", content = "Kontostand 471123 Euro"; std::string text = "Mein Kennwort ist " + word + ". "; for (int i = 0; i < 150; i++) text += "w" + std::to_string(i * 37 % 997) + " ";
    std::vector<std::string> secrets = {word, rule, name, content, "messages", "assistant"}; for (auto& w : windows(m.tok.encode(text))) secrets.push_back(w);
    Open first(m, one); ChatEngine& e = first.e; e.set_rules(anna, rule); const Json f = e.add_file(anna, Json::object({{"name", name}, {"text", content}})); Json with = Json::array(); with.a.push_back(Json(f.str("id"))); e.add_file(anna, Json::object({{"name", name}, {"text", content}}));
    ask(e, anna, "1-1", text, with); for (int i = 0; i < 4; i++) ask(e, anna, "1-1", text + std::to_string(i)); const Json said = e.read(anna, "1-1");
    make_plain(m, at, v, two + "/1-1"); put_bytes(two + "/.rules", rule); const int plain = found(two, secrets);
    check("nothing of a conversation can be read on disk", said.find("messages")->a.size() == 10 && plain == (int)secrets.size() && !found(one, secrets));  // the plain form shows that what is looked for would be found
    {
        const std::string none = trouble([&] { e.read(anna, "3-3"); }); bool ok = !none.empty(); auto same_as_none = [&](auto&& what) { ok &= trouble(what) == none; };
        same_as_none([&] { e.read(bert, "1-1"); }); same_as_none([&] { e.rename(bert, "1-1", "x"); }); same_as_none([&] { e.ask(bert, Json::object({{"chat", "1-1"}, {"text", "x"}})); });
        ok &= trouble([&] { e.file(bert, "1-1", f.str("id")); }) == trouble([&] { e.file(anna, "1-1", "3-3"); }); e.remove(bert, "1-1"); ok &= e.list(bert).a.empty() && e.search(bert, word).a.empty() && e.rules(bert).empty() && e.list(anna).a.size() == 1 && e.search(anna, word).a.size() == 1 && e.rules(anna) == rule && e.file(anna, "1-1", f.str("id")) == content;
        const auto a = e.ask(anna, Json::object({{"chat", "2-2"}, {"new", true}, {"text", text}, {"options", Json::object({{"temperature", 0}, {"max_tokens", 100000}})}}));
        while (e.live(anna, "2-2") && e.status(anna).str("answering") != "2-2") std::this_thread::yield();
        const Json s = e.status(), b = e.status(bert); ok &= s.dump() == "{\"busy\":true}" && b.str("answering").empty() && b.find("busy")->b && !e.live(bert, "2-2") && e.live(anna, "2-2") == a;
        e.stop(bert, ""); e.stop(bert, "2-2"); e.hurry(bert, "2-2"); e.stop(anna, "2-2"); const auto mine = ask(e, bert, "2-2", "x");  // after the other one, which has the same name
        ok &= mine.find("\"done\"") != std::string::npos && e.read(anna, "2-2").find("messages")->a.size() == 2 && e.read(bert, "2-2").find("messages")->a.size() == 2 && e.read(bert, "2-2").str("title") == "x"; e.remove(bert, "2-2"); ok &= e.list(anna).a.size() == 2; e.remove(anna, "2-2");
        check("what is somebody else's does not exist", ok);
    }
    {   // Files are read while the question is still being written, for two people under the same name.
        bool ok = true; auto add = [&](const Secret& who, const std::string& what) { Json l = Json::array(); l.a.push_back(Json(e.add_file(who, Json::object({{"name", name}, {"text", content + what + content}})).str("id"))); return l; };
        auto early = [&](const Secret& who, const char* id, const Json& files) { return e.read_early(who, Json::object({{"chat", id}, {"text", "a"}, {"files", files}, {"options", Json::object({})}})).num("done"); };
        auto all = [&](const Secret& who, const char* id, const Json& files) { for (int i = 0; i < 6000; i++) { if (early(who, id, files) == 1) return true; std::this_thread::sleep_for(std::chrono::milliseconds(5)); } return false; };
        auto turns = [&](const Secret& who, const std::string& id) { return TurnLog(one + "/" + owner_id(who) + "/" + id + "/tokens", m.ws->mark(), Vault(who, id)).read(); }; auto read = [](const std::string& l) { return Json::parse(l.substr(6)).num("read_tokens"); };
        const char* const q = "What does it say?"; ask(e, anna, "4-1", q, add(anna, " anna ")); const std::string whole = ask(e, bert, "4-1", q, add(bert, " his own "));
        const Json a = add(anna, " anna "), b = add(bert, " his own "); ok &= all(anna, "4-2", a) && fs::exists(fs_path(home + "/4-2/memory.kv")) == !m.memory_files().empty() && !found(one, secrets);
        const std::string his = ask(e, bert, "4-2", q, b); ok &= read(his) == read(whole) && turns(bert, "4-2") == turns(bert, "4-1") && !fs::exists(fs_path(home + "/4-2"));
        ok &= all(anna, "4-2", a); const std::string mine = ask(e, anna, "4-2", q, a); ok &= read(mine) < 40 && !turns(anna, "4-1").empty() && turns(anna, "4-2") == turns(anna, "4-1") && turns(anna, "4-2") != turns(bert, "4-2") && !found(one, secrets);
        const Json c = add(anna, " anna "), d = add(bert, " his own "); ok &= all(anna, "4-3", c) && !early(bert, "4-3", d) && all(bert, "4-3", d) && !fs::exists(fs_path(home + "/4-3")) && !found(one, secrets);  // who came last is first
        for (const char* id : {"4-1", "4-2", "4-3"}) { e.remove(anna, id); e.remove(bert, id); } check("what is read early changes nothing and stays with whose it is", ok);
    }
    {   // The program is stopped at every place where names change while a conversation is taken over.
        bool ok = true; const std::string mine = two + "/" + owner_id(anna); put_bytes(two + "/1-1/notes.md", "not ours"); fs::create_directories(fs_path(two + "/1-3")); put_bytes(two + "/1-3/chat.json", "{\"messages\":[]}");
        fs::create_directories(fs_path(mine + "/.new-1-1")); put_bytes(mine + "/.new-1-1/chat.json", "half");
        { Open second(m, two); ChatEngine& x = second.e; ok &= !fs::exists(fs_path(mine + "/.new-1-1")) && x.plain() == 2 && x.list(anna).a.empty() && x.adopt(anna) == 2 && !x.plain() && x.rules(anna) == rule && x.read(anna, "1-1").dump() == said.dump() && x.read(anna, "1-3").find("messages")->a.empty() && bytes_of(fs_path(two + "/1-1/notes.md")) == "not ours" && x.adopt(bert) == 0; }
        check("plain conversations are taken over", ok && !found(two, secrets));
        fs::copy(fs_path(mine + "/1-1"), fs_path(mine + "/.new-1-1"), fs::copy_options::recursive); make_plain(m, mine + "/1-1", v, mine + "/.old-1-1"); fs::remove_all(fs_path(mine + "/1-1"));
        const auto settled = [&] { const ChatEngine y(m, two, WebSearch("")); return y.read(anna, "1-1").dump() == said.dump() && !found(two, secrets); }; ok &= settled(); make_plain(m, mine + "/1-1", v, mine + "/.old-1-1"); ok &= settled();
        make_plain(m, mine + "/1-1", v, mine + "/.old-1-1"); fs::rename(fs_path(mine + "/1-1"), fs_path(mine + "/.new-1-1")); fs::create_directories(fs_path(mine + "/1-1")); put_bytes(mine + "/1-1/memory.kv", "read early"); ok &= settled(); check("whenever that is stopped", ok); Open third(m, two); ChatEngine& x = third.e;
        const std::string a = ask(e, anna, "1-1", "Und weiter?"), b = ask(x, anna, "1-1", "Und weiter?"); auto read = [](const std::string& l) { return Json::parse(l.substr(6)).num("read_tokens"); };
        check("and go on as they would have", read(a) > 0 && read(a) == read(b) && e.read(anna, "1-1").find("messages")->a.back().str("text") == x.read(anna, "1-1").find("messages")->a.back().str("text"));
    }
    {
        // Every kind of file is damaged in every way. Only of the text this is told. All else is read again, and the answer is the one that would have come.
        bool ok = true; const std::string keep = dir + "/kept", bit = "bit", noise = "noise", half = "half", none = "none", older = "older"; const auto memory = m.memory_files(); Json l = Json::array(); l.a.push_back(Json(e.add_file(bert, Json::object({{"name", name}, {"text", content}})).str("id")));
        const auto damaged = [&](const std::string& id, bool long_one) {
            const std::string to = home + "/" + id; ask(e, anna, id.c_str(), long_one ? "Bis gleich" : text.substr(0, 200), long_one ? Json::array() : [&] { Json x = Json::array(); x.a.push_back(Json(e.add_file(anna, Json::object({{"name", name}, {"text", content}})).str("id"))); return x; }());
            // Reading early for somebody else saves the state of this one, however little there would be to read again.
            for (int i = 0; i < 6000 && e.read_early(bert, Json::object({{"chat", "5-5"}, {"text", id}, {"files", l}, {"options", Json::object({})}})).num("done") != 1; i++) std::this_thread::sleep_for(std::chrono::milliseconds(5));
            fs::remove_all(fs_path(keep), ec); fs::copy(fs_path(to), fs_path(keep), fs::copy_options::recursive); std::vector<std::string> files; bool saved = false;
            for (auto& i : below(keep)) if (fs::is_regular_file(i)) { files.push_back(utf8(fs::relative(i, fs_path(keep)).generic_u8string())); saved |= files.back().starts_with("state-"); }
            std::sort(files.begin(), files.end()); ok &= saved || memory.empty();
            const auto go_on = [&](const std::string& p, const std::string& how) {
                e.remove(anna, "8-8"); ask(e, anna, "8-8", "x"); fs::remove_all(fs_path(to)); fs::copy(fs_path(keep), fs_path(to), fs::copy_options::recursive);  // another one in between, so that it is read from disk
                if (how == older) {  // without checksums, and then with what is not a number
                    const Vault mine(anna, id); const std::string f = to + "/" + p, s = read_sealed(f, mine); const int64_t len = std::stoll(p.substr(6)); write_sealed(f, mine, std::string_view(s).substr(0, s.size() - size_t(std::min(len, m.opt.context)) * 4));
                    const Units u(mine, ".kv"); const size_t unit = memory[0].unit, at = size_t(len - 3); std::string b = bytes_of(fs_path(to + "/memory.kv")); std::memset(&b[at * unit], 0xff, unit); u.seal(at, &b[at * unit], &b[at * unit], unit); put_bytes(to + "/memory.kv", b);
                } else if (!p.empty()) { std::string b = bytes_of(fs_path(to + "/" + p)); const size_t k = rng() % b.size(); if (how == bit) b[k] ^= 4; else if (how == noise) for (size_t i = k / 16 * 16; i < std::min(b.size(), k / 16 * 16 + 16); i++) b[i] = char(rng()); else b.resize(how == half ? b.size() / 2 : 0); put_bytes(to + "/" + p, b); }
                const std::string t = trouble([&] { ok &= ask(e, anna, id.c_str(), "Noch da?").find("\"done\"") != std::string::npos; }); return t.empty() ? e.read(anna, id).find("messages")->a.back().str("text") : "";
            };
            const std::string right = go_on("", ""); ok &= !right.empty();
            for (auto& p : files) for (auto& how : p.starts_with("memory") ? std::vector<std::string>{bit, noise, bit, noise, bit, noise, half, none} : std::vector<std::string>{bit, half, none, older}) {
                if (long_one ? !p.starts_with("memory") || how != bit : how == older && (memory.size() != 1 || !p.starts_with("state-"))) continue;
                const std::string got = go_on(p, how); const bool as = p == "chat.json" ? got.empty() : p == "tokens" || long_one ? !got.empty() : got == right;  // the text alone makes slightly other tokens, and what a long one has forgotten depends on how it was read
                ok &= as; if (!as) std::printf("  %s, %s: %s\n", p.c_str(), how.c_str(), got.empty() ? "no answer" : "another answer");
            }
        };
        damaged("7-7", false); damaged("1-1", true);
        check("damaged files cost time, or are told", ok); fs::remove_all(fs_path(keep), ec);
    }
    {   // What becomes useless while the program runs goes too, but nothing it is working on.
        const std::string three = dir + "/daily", mine = three + "/" + owner_id(anna); fs::remove_all(fs_path(three), ec); Open one_day(m, three, 0.2); ChatEngine& x = one_day.e; ask(x, anna, "1-1", "Hallo"); ask(x, anna, "1-2", "Hallo");
        const auto put = [&](const std::string& p, int hours) { const fs::path f = fs_path(three + "/" + p); fs::create_directories(f.parent_path()); put_bytes(utf8(f), "x"); fs::last_write_time(f, fs::file_time_type::clock::now() - std::chrono::hours(hours)); return f; };
        const std::vector<fs::path> gone = {put(".start-1/state", 24 * 40), put(owner_id(anna) + "/2-2/memory.kv", 9), put(owner_id(anna) + "/.files/3-3", 49), put(owner_id(anna) + "/1-1/state-7.tmp", 2)}, stay = {put(owner_id(anna) + "/.rules.tmp", 0), put(owner_id(anna) + "/.files/4-4", 1), put("letter.tmp", 999), fs_path(mine + "/1-1/chat.json")};
        bool all = false; for (int i = 0; i < 200 && !all; i++) { std::this_thread::sleep_for(std::chrono::milliseconds(50)); all = std::none_of(gone.begin(), gone.end(), [](auto& p) { return fs::exists(p); }); }
        ask(x, anna, "1-1", "Und weiter?"); check("a program that runs on cleans up every day", all && std::all_of(stay.begin(), stay.end(), [](auto& p) { return fs::exists(p); }) && x.read(anna, "1-1").find("messages")->a.size() == 4);
    }
}

}  // namespace mk
