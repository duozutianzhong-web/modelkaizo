#include "models_here.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <mutex>
#include <stdexcept>
#include <thread>

#include "bench_pc.h"
#include "eyes.h"
#include "hub.h"
#include "offers.h"
#include "other_model.h"
#include "pack.h"
#include "pc_limits.h"
#include "places.h"
#include "platform.h"
#include "update.h"
#include "way.h"

namespace fs = std::filesystem;
namespace mk::models_here {
namespace {
// Kept in the settings:
//   model-none=1    there is to be no model                      model-at=   the folder that new ones are loaded into, if it is not the usual one
//   model-in-N=     another folder with models that can be used: one that was model-at before, or that of an earlier installation
//   model-gone=ID   to be deleted by the next start              model-swap=ID   what has come into the folder kAgain is to take its place
//   model-fetch=ID  is being loaded; with "again " before it, beside the one that is there
//   hub-NAME=      where on the hub that model is from: repository, commit, files and their checksums, and what is told about it
//   loaded-NAME=   the folder outside ours to which the program itself has loaded that model
//   model-try=      a model to open from the next start on       model-trying=   that is what is being done: 1, 2 the first or second time, 0 it failed      model-before=   the one until then, if any
const char* const kAgain = "again";
constexpr uint64_t kPiece = 8 << 20;
struct { std::mutex m; bool opened = false; std::vector<std::string> folders; std::string model, chats, folder, id, step, why, from; bool again = false, stop = false, trying = false; double done = 0, left = 0; uint64_t got = 0; std::function<void()> leave; std::function<bool()> idle;
    std::map<std::string, Offer> known; std::vector<std::pair<std::string, Offer>> looked; double disk = 0, copies = 0; bool measured = false; } s;  // known: from the hub, by name; looked: what the last pages offered, by "REPO COMMIT PATH"; disk, copies: bytes a second

using Settings = std::map<std::string, std::string>;
std::string get(const Settings& o, const char* k) { const auto i = o.find(k); return i == o.end() ? "" : i->second; }
bool there(const std::string& p) { std::error_code ec; return fs::exists(fs_path(p), ec); }
std::string in(const std::string& folder, const std::string& name) { return utf8(fs_path(folder) / fs_path(name)); }
std::string whole(const std::string& p) { return utf8(fs::absolute(fs_path(p)).lexically_normal()); }
std::string in_settings(const std::string& m) { return places::inside(m) ? utf8(fs_path(m).lexically_relative(fs_path(places::data().folder))) : m; }
const Offer* offer(const std::string& id) { for (auto& o : shelf()) if (o.id == id) return &o; const auto i = s.known.find(id); return i == s.known.end() ? nullptr : &i->second; }
const Source* source(const std::string& id) { const Offer* o = offer(id); return o ? &o->source : nullptr; }
bool standard(const std::string& id) { return id == "small" || id == "large"; }
std::string parent(const std::string& p) { return p.empty() ? "" : utf8(fs_path(whole(p)).parent_path()); }
std::string id_of(const std::string& model) { if (model.empty()) return ""; const std::string n = utf8(fs_path(model).stem()); for (const char* i : {"small", "large"}) if (const Source* x = source(i); x && x->name() == n) return i; return std::count(s.folders.begin(), s.folders.end(), parent(model)) ? n : "own"; }
std::string called(const std::string& id) { return id == "small" ? "軽量版" : id == "large" ? "8ビット版" : id == "eyes" ? "画像を見るためのファイル" : offer(id) ? "「" + offer(id)->title + "」" : id == "own" ? "モデル" : "「" + id + "」"; }
std::string name_of(const std::string& id) { return id == "eyes" ? "vision.gguf" : (source(id) ? source(id)->name() : id) + ".mkp"; }
std::vector<std::string> begun_in(const std::string& folder, const std::string& id);
std::string home(const std::string& id) {  // the folder where it lies, or goes on arriving, or else is to come into
    for (auto& f : s.folders) if (there(in(f, name_of(id)))) return f;
    for (auto& f : s.folders) if (!begun_in(f, id).empty()) return f;
    return id == "eyes" && std::count(s.folders.begin(), s.folders.end(), parent(s.model)) ? parent(s.model) : s.folder;
}
std::string file(const std::string& id) { return id == "own" ? s.model : in(home(id), name_of(id)); }
bool reserved(const std::string& id) { return standard(id) || id == "eyes" || id == "own"; }
// Any other model that can be used as it is, in our folder. What is read of each is kept as long as its file stays the same.
struct Read { uint64_t size; fs::file_time_type time; std::string family, table; bool good; };
const Read& read_of(const std::string& m) {
    static std::map<std::string, Read> all; std::error_code ec; const uint64_t size = fs::file_size(fs_path(m), ec); const auto time = fs::last_write_time(fs_path(m), ec); if (const auto i = all.find(m); i != all.end() && i->second.size == size && i->second.time == time) return i->second;
    Read r{size, time, "", "", false}; try { File f; f.open(m); const PackDir d = read_pack_dir(f); r.family = d.text("architecture"); r.table = d.ngram_file; r.good = true; } catch (const std::exception&) {} return all[m] = r;
}
std::vector<std::string> others() {
    std::vector<std::string> r; std::error_code ec; for (auto& f : s.folders) for (auto& e : fs::directory_iterator(fs_path(f), ec)) if (e.path().extension() == ".mkp" && e.is_regular_file(ec)) if (const std::string n = utf8(e.path().stem()); !reserved(n) && !standard(id_of(utf8(e.path()))) && read_of(utf8(e.path())).good) r.push_back(n);
    std::sort(r.begin(), r.end()); r.erase(std::unique(r.begin(), r.end()), r.end()); return r;
}
bool is_other(const std::string& id) { const auto l = others(); return std::find(l.begin(), l.end(), id) != l.end(); }
bool with_eyes() { const std::string id = id_of(s.model); return standard(id) || id == "own" || id.starts_with("Qwen4-35B-A3B"); }  // the one in use can have use for that file
std::string table_of(const std::string& m) { try { File f; f.open(m); return read_pack_dir(f).ngram_file; } catch (const std::exception&) { return ""; } }

std::vector<std::string> begun_in(const std::string& folder, const std::string& id) {  // of an unfinished download, also of one beside the model
    std::vector<std::string> r; std::error_code ec; const Source* x = source(id);
    for (const std::string& d : {folder, in(folder, kAgain)}) for (auto& e : fs::directory_iterator(fs_path(d), ec)) {
        const std::string n = utf8(e.path().filename()); if (e.is_directory(ec)) continue;
        bool its = id == "eyes" ? n == "vision.gguf.part" : x && (n.starts_with(x->name() + ".mkp.part") || n.starts_with(x->name() + ".mkp.piece-") || n == x->name() + ".mkp.guess.part" || (n == x->name() + ".mkp.guess" && (d != folder || !there(in(folder, name_of(id))))));
        if (x) for (auto& f : x->files) its |= n == in_folder("", f) + ".part" || (d != folder && n == in_folder("", f));
        if (d != folder) its |= id == "eyes" ? n == "vision.gguf" : x && n == x->name() + ".mkp";
        if (its) r.push_back(utf8(e.path()));
    }
    return r;
}
std::vector<std::string> begun(const std::string& id) { return begun_in(home(id), id); }
void forget(const std::string& id) { if (s.known.count(id) && !there(file(id)) && begun(id).empty()) places::change_settings({{"hub-" + id, ""}}), s.known.erase(id); }  // where it is from, once nothing of it is left
void remove(const std::string& id) {  // throws if it cannot
    const std::string at = file(id), folder = parent(at); if (at.empty() || !ours(at)) return;
    if (const Source* x = source(id)) {  // the table, unless another model here reads it; the model last, so that this can be done again
        std::error_code ec; bool read = false; for (auto& e : fs::directory_iterator(fs_path(folder), ec)) if (e.path().extension() == ".mkp" && utf8(e.path().filename()) != x->name() + ".mkp") { const std::string t = table_of(utf8(e.path())); for (auto& f : x->files) read |= !t.empty() && t == in_folder("", f); }
        if (!read) for (auto& f : x->files) fs::remove(fs_path(in_folder(folder, f)));
    }
    fs::remove(fs_path(at + ".guess")); fs::remove(fs_path(at)); gone(at); forget(id);
}
void remove_begun(const std::string& id) { const std::string at = home(id); for (auto& p : begun(id)) fs::remove(fs_path(p)); std::error_code ec; fs::remove(fs_path(in(at, kAgain)), ec); forget(id); }  // the folder only if it is empty
uint64_t arrived(const std::string& id, const Source& x, const std::string& to) { uint64_t n = loaded_before(x, to); for (auto& p : begun(id)) if (p.find(".mkp.guess") != p.npos) n += size_of(p); return n; }  // of the model itself: a plan for it is nothing to go on from
void swap(const std::string& id) {  // table first; what is left there after a power cut comes the next time
    const std::string at = home(id), from = in(at, kAgain); std::vector<std::string> names; if (const Source* x = source(id)) { for (auto& f : x->files) names.push_back(in_folder("", f)); if (x->guess.size) names.push_back(x->name() + ".mkp.guess"); names.push_back(x->name() + ".mkp"); } else names = {"vision.gguf"};
    for (auto& n : names) if (there(in(from, n))) replace_file(in(from, n), in(at, n));
    std::error_code ec; fs::remove(fs_path(from), ec);
}
uint64_t missing(const std::string& id, bool again) {
    const std::string to = again ? in(home(id), kAgain) : home(id); const Source* x = source(id);
    if (!x && id != "eyes") return 0;
    const uint64_t need = x ? (!again && there(file(id)) ? 0 : space_needed(*x, to) + (again || !there(file(id) + ".guess") ? x->guess.size : 0)) : kQwen4.eyes.size - std::min(kQwen4.eyes.size, size_of(in(to, "vision.gguf.part"))) + (uint64_t(200) << 20), is = room(places::existing(to)); return is && is < need ? need - is : 0;
}
// What he typed, pasted or chose from a list: with or without quotes, ~/NAME, or a name in the folder `from`.
fs::path named(std::string p, const std::string& from) {
    const size_t a = p.find_first_not_of(" \t\r\n"), z = p.find_last_not_of(" \t\r\n"); p = a == std::string::npos ? "" : p.substr(a, z - a + 1); if (p.size() > 1 && (p[0] == '"' || p[0] == '\'') && p.back() == p[0]) p = p.substr(1, p.size() - 2);
    if (p.empty()) throw std::runtime_error("ファイルの場所を入力してください。"); if (const char* user = std::getenv("HOME"); user && p.starts_with("~/")) p = user + p.substr(1);
    if (from.empty() && !fs_path(p).is_absolute()) throw std::runtime_error("フォルダの場所を、最初から書いてください。例: " + std::string(drives().empty() ? "/media/disk/models" : "D:\\models"));
    return fs::absolute(fs_path(from) / fs_path(p)).lexically_normal();
}
std::string folder_named(const std::string& typed) {  // one that models can come into
    fs::path p = named(typed, ""); if (!p.has_filename() && p.has_relative_path()) p = p.parent_path(); const std::string at = utf8(p), is = places::existing(at); std::error_code ec;
    if (!there(is)) throw std::runtime_error("このドライブが見つかりません: " + at); if (!fs::is_directory(fs_path(is), ec)) throw std::runtime_error("これはフォルダではありません: " + is);
    if (!places::writable(is)) throw std::runtime_error("このフォルダには書き込めません: " + is); return at;
}
bool is_model(const fs::path& p) { std::string e = utf8(p.extension()); for (char& c : e) c = (char)std::tolower((unsigned char)c); return e == ".mkp" || e == ".gguf"; }
// Those in our folder that can be chosen: no standard one, no part of another, and not the one in use
Json choices() {
    std::vector<std::string> all, no{utf8(fs_path(s.model).filename()), "vision.gguf"}; std::error_code ec; for (const char* i : {"small", "large"}) if (const Source* x = source(i)) { no.push_back(x->name() + ".mkp"); for (auto& f : x->files) no.push_back(in_folder("", f)); }
    for (auto& e : fs::directory_iterator(fs_path(s.folder), ec)) if (is_model(e.path()) && e.is_regular_file(ec)) all.push_back(utf8(e.path().filename()));
    for (auto& n : all) if (n.ends_with(".mkp")) no.push_back(table_of(in(s.folder, n))); else { const auto l = pieces(n); no.insert(no.end(), l.begin() + 1, l.end()); if (there(in(s.folder, packed_name(l[0])))) no.push_back(l[0]); }
    std::sort(all.begin(), all.end()); Json r = Json::array(); for (auto& n : all) if (std::find(no.begin(), no.end(), n) == no.end()) r.a.push_back(n); return r;
}
void keep_in_sight(Settings& to, const std::string& folder) {  // what lies there stays in the list, wherever new ones go
    const auto o = places::settings(); if (folder == whole(places::models())) return; int n = 0; for (auto& [k, v] : o) if (k.starts_with("model-in-")) { if (whole(v) == folder) return; n = std::max(n, std::atoi(k.c_str() + 9)); }
    to["model-in-" + std::to_string(n + 1)] = folder;
}
void try_next(const std::string& model) {  // from the next start on; if it does not open, the one of now comes back
    Settings to{{"model-try", in_settings(model)}, {"model-before", s.model.empty() ? "" : in_settings(s.model)}};
    if (!s.model.empty() && id_of(s.model) != "own") keep_in_sight(to, parent(s.model));
    if (!s.model.empty() && parent(s.model) != parent(model)) { if (get(places::settings(), "dir").empty() && s.chats != whole(places::data().folder + "/chats")) to["dir"] = s.chats; }  // where the standard ones are, and conversations that lie beside a model: both are found by the one in use
    places::change_settings(to);
}
std::string start_again(const std::string& why) { const bool does = update::again(why); if (does && s.leave) s.leave(); return does ? "waiting" : "later"; }

void run() {
    std::string id, to; bool again; std::optional<Source> from; { std::lock_guard<std::mutex> l(s.m); id = s.id; again = s.again; to = again ? in(home(id), kAgain) : home(id); if (const Source* x = source(id)) from = *x; }
    const auto stopped = [] { std::lock_guard<std::mutex> l(s.m); return s.stop; };
    Way way = from ? Way(*from) : Way(kQwen4.eyes.size, kQwen4.eyes.size, 0); double before = 0, share = 1;  // of what is to be done: where this file begins, and how much it is
    bool eyes = false; if (from) { std::lock_guard<std::mutex> l(s.m); eyes = !again && s.model.empty() && standard(id) && kQwen4.eyes.size && !there(in(to, "vision.gguf")); if (eyes) share = double(from->bytes()) / double(from->bytes() + kQwen4.eyes.size); }  // a new installation sees pictures at once
    const Tell tell = [&](const Progress& p) {
        std::lock_guard<std::mutex> l(s.m); if (s.stop) throw Stopped("");
        if (p.step == Progress::Loading && p.rate > 0) s.why.clear();
        s.step = p.step == Progress::Checking || p.step == Progress::Converting ? "checking" : "loading"; way.at(p, now_s()); s.done = before + share * way.done; s.left = way.left; if (!before) s.got = way.got;
    };
    try {
        fs::create_directories(fs_path(to));
        for (bool here = false; !here;) try { if (from) { fetch_guess(*from, to, tell); fetch(*from, to, tell, kPiece); } else fetch_eyes(to, tell); here = true; }
            catch (const Offline&) { { std::lock_guard<std::mutex> l(s.m); s.why = "つながらないので待っています。つながったら続きから始めます。"; } for (int i = 0; i < 600 * kWaits && !stopped(); i++) std::this_thread::sleep_for(std::chrono::milliseconds(100)); if (stopped()) throw; }
        if (eyes) try { way = Way(kQwen4.eyes.size, kQwen4.eyes.size, 0); before = share; share = 1 - share; fetch_eyes(to, tell); } catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); }  // without it the chat works all the same, and offers it
        std::lock_guard<std::mutex> l(s.m); const bool model = from.has_value(); Settings to_keep{{"model-fetch", ""}};
        if (again) to_keep["model-swap"] = id; if (model && s.model.empty()) to_keep["model-try"] = in_settings(file(id));  // beside another one it only lies there
        places::change_settings(to_keep); const bool used = again && !(model && s.model.empty()) ? id == id_of(s.model) || (id == "eyes" && !s.model.empty() && with_eyes()) : model ? s.model.empty() : !s.model.empty() && with_eyes();
        if (used) s.step = start_again(called(id) + "を使えるようにして、始め直します。"); else { if (again) { swap(id); places::change_settings({{"model-swap", ""}}); } s.step.clear(); s.id.clear(); }
    } catch (const std::exception& e) { std::lock_guard<std::mutex> l(s.m); std::error_code ec; if (again) fs::remove(fs_path(to), ec); s.step.clear(); s.id.clear(); s.why = s.stop ? "" : why_not(e); try { places::change_settings({{"model-fetch", ""}}); if (from && s.stop && !arrived(id, *from, to)) remove_begun(id); forget(id); } catch (const std::exception& x) { std::fprintf(stderr, "%s\n", x.what()); } }
    places::arriving--;
}
void make() {  // from a GGUF file of his own, beside it
    std::vector<std::string> files; { std::lock_guard<std::mutex> l(s.m); files = pieces(s.from); }
    try {
        const std::string out = convert(files, false, [](const Progress& p) { std::lock_guard<std::mutex> l(s.m); if (s.stop) throw Stopped(""); s.done = double(p.done) / double(std::max<uint64_t>(1, p.all)); });
        std::lock_guard<std::mutex> l(s.m); try_next(out); s.step = start_again("選んだモデルに替えて、始め直します。");
    } catch (const std::exception& e) { std::lock_guard<std::mutex> l(s.m); if (!s.stop) std::fprintf(stderr, "%s\n", e.what()); std::error_code ec; fs::remove(fs_path(packed_name(files[0]) + ".part"), ec); s.step.clear(); s.id.clear(); s.why = s.stop ? "" : "このファイルからモデルを作れませんでした。modelkaizoで使えない種類か、壊れたファイルです。元のファイルは、そのまま残っています。"; }
    places::arriving--;
}
void own(const std::string& typed) {
    const fs::path p = named(typed, s.folder); const std::string at = utf8(p); std::error_code ec; if (!fs::is_regular_file(p, ec)) throw std::runtime_error("ファイルが見つかりません: " + at);
    if (!is_model(p)) throw std::runtime_error("使えるのは、.gguf か .mkp で終わる名前のファイルです。"); if (at == s.model) throw std::runtime_error("そのモデルは、いま使っています。");
    std::string model = at; std::vector<std::string> files; const bool made = utf8(p.extension()).size() == 4;
    if (!made) { files = pieces(at); for (auto& f : files) if (!there(f)) throw std::runtime_error("次のファイルも必要です: " + f); model = packed_name(files[0]); }
    if (made || there(model)) {
        std::string table; try { File f; f.open(model); table = read_pack_dir(f).ngram_file; } catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); throw std::runtime_error("このファイルは、modelkaizoのモデルとして読めません: " + model); }
        if (const std::string t = in(utf8(fs_path(model).parent_path()), table); !table.empty() && !there(t)) throw std::runtime_error("次のファイルも必要です: " + t);
        try_next(model); s.id = id_of(model); s.from = model; s.done = s.left = 0; s.got = 0; s.step = start_again("選んだモデルに替えて、始め直します。"); return;
    }
    const std::string dir = utf8(p.parent_path()); uint64_t need = 0; for (auto& f : files) need += size_of(f) * 3 / 2; if (!places::writable(dir)) throw std::runtime_error("使える形に変えたものを同じフォルダに置きますが、このフォルダには書き込めません: " + dir);
    if (const uint64_t is = room(dir); is && is < need) { char b[128]; std::snprintf(b, sizeof b, "使える形に変えるには、ディスクの空きが、あと%.1fGB足りません。", std::max(0.1, double(need - is) / 1e9)); throw std::runtime_error(b); }
    if (need > uint64_t(5) << 30 && !takes_large_files(dir)) throw std::runtime_error("このファイルのあるドライブには、大きなファイルを置けません(FAT32形式のドライブです)。");
    s.id = "own"; s.from = at; s.step = "converting"; s.done = s.left = 0; s.got = 0; s.stop = false; places::arriving++; std::thread(make).detach();
}
void begin(const std::string& id, bool again) { s.id = id; s.again = again; s.step = "loading"; s.done = s.left = 0; s.got = 0; s.why.clear(); s.stop = false; places::arriving++; std::thread(run).detach(); }
void find_folder(const Settings& o) {
    const std::string at = get(o, "model-at"); const bool lies = standard(id_of(s.model)); s.folder = !at.empty() ? whole(at) : lies ? parent(s.model) : whole(places::models());
    s.folders = {s.folder, whole(places::models())}; for (auto& [k, v] : o) if (k.starts_with("model-in-")) s.folders.push_back(whole(v));
    if (lies || std::count(s.folders.begin(), s.folders.end(), parent(s.model))) s.folders.insert(s.folders.begin(), parent(s.model));  // of two of one name that in use comes first
    std::vector<std::string> once; for (auto& f : s.folders) if (!std::count(once.begin(), once.end(), f)) once.push_back(f); s.folders = once;
    s.known.clear(); for (auto& [k, v] : o) if (k.starts_with("hub-")) try { const Offer x = Offer::of(Json::parse(v)); if (!reserved(x.id) && k == "hub-" + x.id) s.known[x.id] = x; } catch (const std::exception& e) { std::fprintf(stderr, "%s: %s\n", k.c_str(), e.what()); }
}

Pc pc() {  // with the lock held
    const Json l = limits::state(); Pc r; r.disk = s.disk; r.copies = s.copies; r.most = double(total_ram_bytes()) * 0.75;
    if (const Json* x = l.find("ram")) r.ram = x->num("now") * 1e9, r.most = std::max(r.ram, x->num("most") * 1e9); if (const Json* g = l.find("gpu")) if (const Json* on = g->find("on"); on && on->b) r.card = std::max(0.0, g->num("now") - 0.5) * 1e9;
    if (const Json* x = l.find("spare")) if (const Json* on = x->find("on")) r.keeps = on->b;
    if (s.model.empty()) { const double own = std::atof(get(places::settings(), "ram").c_str()); r.ram = own > 0 ? own * 1e9 : double(usual_ram_bytes()); r.keeps = get(places::settings(), "spare") == "on"; }
    r.spare = std::max(0.0, l.num("free") * 1e9 - r.ram); return r;  // without a model nothing says it yet
}
void measure() {  // once, if there is a model to read from; half a second
    std::string from; { std::lock_guard<std::mutex> l(s.m); if (s.measured || !s.opened || !s.step.empty() || (s.idle && !s.idle())) return; s.measured = true; from = s.model; for (const char* i : {"small", "large"}) if (from.empty() && source(i) && there(file(i))) from = file(i); if (const auto o = others(); from.empty() && !o.empty()) from = file(o[0]); }
    double disk = 0, copies = 0; try { constexpr size_t kRead = 3300000 / kPage * kPage; File f; if (!from.empty() && (f.open(from, true), f.size() >= 32 * kRead)) if (const auto r = measure_reads(f, kRead, {16}, 0.3); !r.empty()) disk = r[0].rate; } catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); }
    { Buffer b(size_t(1) << 27); std::memset(b.p, 1, b.n); copies = ram_rate(b, physical_cores()) * 1e9; }
    std::lock_guard<std::mutex> l(s.m); s.disk = disk; s.copies = copies; if (from.empty()) s.measured = false;
}
void tell(Json& e, const Offer& o, const Pc& p, double there = 0) {  // what is known of it, and how it would run here
    const auto put = [&](const char* k, const std::string& v) { if (!v.empty()) e.set(k, v); }; put("title", o.title); put("maker", o.maker); put("what", o.what); put("licence", o.source.licence); put("family", o.family); put("thinks", o.thinks); put("note", o.note); e.set("page", "https://huggingface.co/" + o.source.repo); e.set("sees", o.sees);
    const double all = double(o.source.bytes()), bytes = all - (o.source.table < 0 ? 0 : double(o.source.files[size_t(o.source.table)].bytes())); if (o.weights > 0) e.set("bits", std::max(1.0, std::round(bytes * 8 / o.weights)));
    Fit f = fit_of(bytes, o.weights, o.id + " " + o.title, o.family, p); if (standard(o.id)) f.pace = p.disk > 0 ? other_model::pace(o.id == "large", p.disk) : 0, f.waits = f.pace > 0 && f.pace < 1;  // these were measured
    if (p.card > 0) f.pace = 0;  // all of it is about the processor: with a card nothing is known
    e.set("needs", Json::object({{"ram", std::round(f.ram)}, {"disk", there > 0 ? there : standard(o.id) ? all : o.source.table < 0 ? std::round(bytes * 1.2) : double(o.source.packed) + all - bytes}})); e.set("fits", f.fits); put("why", f.why); if (f.waits) e.set("waits", true); if (f.pace > 0) e.set("pace", f.pace < 1 ? f.pace : std::round(f.pace));
}
bool same(const std::string& id, const Source& x) { const Source* k = source(id); return k && k->files.size() == x.files.size() && std::equal(x.files.begin(), x.files.end(), k->files.begin(), [](auto& a, auto& b) { return a.path == b.path && a.sha256 == b.sha256; }); }  // we have that name for the very same files
bool half(const std::string& id) { for (auto& m : places::begun()) if (whole(m) == file(id)) return true; return false; }  // a download of ours that can go on
std::string checked(const std::string& id, const Source& x) {  // why this one cannot be loaded into our folder, seen by its names alone
    if (same(id, x)) return "";
    std::string low = id; for (char& c : low) c = (char)std::tolower((unsigned char)c); const std::string stem = low.substr(0, low.find('.'));
    if (id.empty() || id[0] == '.' || id.size() > 180 || reserved(low) || stem == "con" || stem == "prn" || stem == "aux" || stem == "nul" || ((stem.starts_with("com") || stem.starts_with("lpt")) && stem.size() == 4 && std::isdigit((unsigned char)stem[3]))) return "このファイルの名前は、このPCでは使えません。";
    if (const std::string type = unreadable_in(x.files[0].path); !type.empty()) return cannot_read(type);
    for (auto& f : x.files) if (f.sha256.size() != 64) return "配布元が、届いたファイルを確かめるための値を示していないので、ダウンロードできません。";
    if (source(id) || there(file(id)) || (!half(id) && std::any_of(x.files.begin(), x.files.end(), [](auto& f) { return there(in_folder(s.folder, f)) || there(in_folder(s.folder, f) + ".part"); }))) return "同じ名前のファイルが、もうあります。先にそれを消すか、名前を変えてください。"; return "";
}

std::optional<Json> job_now() {  // of this one or of the other two that load; with the lock held
    if (!s.step.empty()) { Json j = Json::object({{"id", s.id}, {"step", s.step}, {"done", s.done}, {"got", double(s.got)}}); if (s.left > 0) j.set("left", s.left); if (!s.why.empty()) j.set("why", s.why); return j; }
    const auto of = [](const std::string& id, const std::optional<Json>& x) -> std::optional<Json> { if (!x || !(x->str("step") == "loading" || x->str("step") == "checking" || x->str("step") == "waiting" || x->str("step") == "later")) return {}; Json j = Json::object({{"id", id}, {"step", x->str("step")}, {"done", x->num("done")}, {"got", x->num("got")}}); if (x->num("left") > 0) j.set("left", x->num("left")); if (!x->str("why").empty()) j.set("why", x->str("why")); return j; };
    if (const auto m = other_model::state()) if (const auto j = of(m->num("now") ? "small" : "large", m)) return j;
    return of("eyes", eyes::state());
}
}  // namespace

bool ours(const std::string& path) { const fs::path p = fs_path(whole(path)); return places::inside(utf8(p)) || get(places::settings(), ("loaded-" + utf8(p.stem())).c_str()) == utf8(p.parent_path()); }
void loading(const Source& x, const std::string& folder) {
    const fs::path p = fs_path(whole(in(folder, x.name() + ".mkp"))); if (places::inside(utf8(p)) || there(utf8(p)) || std::any_of(x.files.begin(), x.files.end(), [&](auto& f) { return there(in_folder(folder, f)); })) return;
    places::change_settings({{"loaded-" + x.name(), utf8(p.parent_path())}});
}
void gone(const std::string& path) { const fs::path p = fs_path(whole(path)); if (const std::string k = "loaded-" + utf8(p.stem()); get(places::settings(), k.c_str()) == utf8(p.parent_path())) places::change_settings({{k, ""}}); }
// Nothing says yet which model is to be used: one that lies here, of several the standard one or else the newest. Without one a download goes on that was begun in the window of an earlier version.
static void first() {
    std::string at; std::error_code ec; const auto complete = [](const std::string& m) { const Read& r = read_of(m); return r.good && (r.table.empty() || there(in(parent(m), r.table))); };
    for (const char* i : {"small", "large"}) if (at.empty() && source(i) && there(file(i)) && complete(file(i))) at = file(i);
    if (at.empty()) for (auto& n : others()) if (!complete(file(n))) continue; else if (at.empty() || fs::last_write_time(fs_path(file(n)), ec) > fs::last_write_time(fs_path(at), ec)) at = file(n);
    if (!at.empty()) return places::change_settings({{"model-try", in_settings(at)}});
    Settings to{{"model-none", "1"}};
    for (auto& m : places::begun()) if (const fs::path p = fs_path(m); fs::is_directory(p.parent_path(), ec) && !there(m)) {
        const std::string folder = whole(utf8(p.parent_path())); if (folder != s.folder) to["model-at"] = folder;
        for (auto& o : shelf()) if (o.source.name() == utf8(p.stem())) to["model-fetch"] = o.id;
        if (!to.count("model-fetch")) s.why = "「" + utf8(p.stem()) + "」のダウンロードが途中です。「さがす」で同じモデルの同じファイルを選ぶと、続きから始まります。"; break;
    }
    places::change_settings(to);
}
bool settle() {
    auto o = places::settings(); s.model = get(o, "model"); find_folder(o);
    if (const std::string id = get(o, "model-gone"); !id.empty()) try {
        remove(id); Settings to{{"model-gone", ""}};
        if (id != "eyes") { to["model"] = ""; to["model-none"] = "1"; if (!s.model.empty() && id == "own") s.model.clear(), find_folder(o); if (!s.model.empty() && id != "own") keep_in_sight(to, parent(s.model)); for (const char* k : {"model-load", "model-next", "model-tried", "model-old", "model-asked", "model-try", "model-trying", "model-before"}) to[k] = ""; for (const char* i : {"large", "small"}) if (i != id && source(i) && there(file(i))) to["model-try"] = in_settings(file(i)); }  // the other one, if it is there
        places::change_settings(to);
    } catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); s.why = called(id) + "を消せませんでした。ほかのプログラムが使っていないか確かめて、もう一度お試しください。"; places::change_settings({{"model-gone", ""}}); }
    if (const std::string id = get(o, "model-swap"); !id.empty()) try { swap(id); places::change_settings({{"model-swap", ""}}); } catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); s.why = called(id) + "を入れ替えられませんでした。次に開いたときに、もう一度入れ替えます。"; }
    o = places::settings(); if (get(o, "model").empty() && get(o, "model-none").empty() && get(o, "model-try").empty() && get(o, "model-trying").empty()) first(), o = places::settings();
    if (get(o, "model-trying") == "1" && there(s.model)) places::change_settings({{"model-trying", "2"}}), s.trying = true;  // that start was stopped, by whoever closed the window or by a power cut: once more
    else if (!get(o, "model-trying").empty()) { const std::string before = get(o, "model-before"); s.why = "替えたモデルでは始められなかったので、" + std::string(before.empty() ? "モデルなしで始めました。" : "元のモデルに戻しました。") + (!source(id_of(s.model)) ? "そのファイルは、modelkaizoで使えない種類か、壊れています。" : "もう一度ダウンロードすると直ることがあります。"); places::change_settings({{"model", before}, {"model-none", before.empty() ? "1" : ""}, {"model-trying", ""}, {"model-before", ""}}); }
    else if (const std::string to = get(o, "model-try"); !to.empty()) places::change_settings({{"model", to}, {"model-none", ""}, {"model-try", ""}, {"model-trying", "1"}}), s.trying = true;
    o = places::settings(); s.model = get(o, "model"); find_folder(o);
    if (!s.model.empty() && !there(s.model)) { std::printf("前に使ったモデルが見つかりません: %s\n", s.model.c_str()); if (get(o, "model-old").empty() || !there(in(parent(s.model), get(o, "model-old") + ".mkp"))) { s.why = "前に使ったモデルが見つかりません: " + s.model; return false; } }
    return get(o, "model-none").empty();
}
void opened(const std::string& model, const std::string& chats, const std::function<void()>& leave, const std::function<bool()>& idle) {
    std::lock_guard<std::mutex> l(s.m); const auto o = places::settings(); s.opened = true; s.idle = idle; s.model = model.empty() ? "" : whole(model); s.chats = whole(chats); s.leave = leave; find_folder(o);
    if (std::string f = get(o, "model-fetch"); !f.empty()) { const bool again = f.starts_with("again "); if (again) f = f.substr(6); if (source(f) || f == "eyes") begin(f, again); }
}
void failed() { if (s.trying) try { places::change_settings({{"model-trying", "0"}}); } catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); } }
void works() { s.trying = false; try { if (!get(places::settings(), "model-trying").empty()) places::change_settings({{"model-trying", ""}, {"model-before", ""}}); } catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); } }

std::string sight(const std::string& model) {
    const std::string beside = in(parent(model), "vision.gguf"), id = id_of(model); if (there(beside)) return beside;
    if (standard(id) || id.starts_with("Qwen4-35B-A3B")) for (auto& f : s.folders) if (there(in(f, "vision.gguf"))) return in(f, "vision.gguf");
    return "";
}
std::string title() { std::lock_guard<std::mutex> l(s.m); const Offer* o = s.opened && !s.model.empty() ? offer(id_of(s.model)) : nullptr; return o ? o->title : ""; }
std::optional<Json> job() { std::lock_guard<std::mutex> l(s.m); return s.opened ? job_now() : std::nullopt; }
Json state() {
    measure(); std::lock_guard<std::mutex> l(s.m); if (!s.opened) throw std::runtime_error("モデルを消したり足したりできるのは、start.batかstart.shで開いたときだけです。");
    const std::string used = id_of(s.model); const auto j = job_now(); const std::string busy = j ? j->str("id") : ""; const Pc here = pc();
    const auto entry = [&](const std::string& id) {
        const Source* x = source(id); const std::string at = file(id); const bool is = there(at), mine = ours(at), now = is && (id == "eyes" ? !s.model.empty() && with_eyes() : id == used); uint64_t size = is ? size_of(at) : 0, part = 0;
        if (is && x) for (auto& f : x->files) size += size_of(in_folder(parent(at), f)); for (auto& p : begun(id)) part += size_of(p);
        Json can = Json::array(); if (busy != id) { if (is) can.a.push_back(mine ? "delete" : now ? "forget" : ""); if (part) can.a.push_back("part"); if (busy.empty() && (x || id == "eyes")) { if (!is) can.a.push_back("load"); else if (mine) can.a.push_back("again"); } if (is && id != "eyes" && !now && busy.empty()) can.a.push_back("use"); std::erase_if(can.a, [](auto& c) { return c.s.empty(); }); }
        Json e = Json::object({{"id", id}, {"name", id == "eyes" ? "vision.gguf" : utf8(fs_path(at).stem())}, {"size", double(x ? x->bytes() : id == "eyes" ? kQwen4.eyes.size : size)}, {"there", double(size)}, {"whole", is}, {"part", double(part)}, {"used", now}, {"ours", mine}, {"where", at}, {"can", can}});
        if (standard(id) && !now && !s.model.empty() && home(id) != parent(s.model)) e.set("apart", true);
        if (id != "own" && busy != id) if (const uint64_t m = missing(id, is)) e.set("missing", double(m));
        if (const Offer* o = offer(id)) tell(e, *o, here, is ? double(size) : 0); else if (id == "eyes") { e.set("title", called(id)); e.set("maker", source("small") ? offer("small")->maker : ""); e.set("licence", kQwen4.licence); } else if (is && id != "eyes") if (const Read& r = read_of(at); r.good) { e.set("family", r.family); e.set("sees", r.family == "qwen4exp" && id.starts_with("Qwen4-35B-A3B")); const Fit f = fit_of(double(size), 0, id, r.family, here); e.set("needs", Json::object({{"ram", std::round(f.ram)}, {"disk", double(size)}})); e.set("fits", f.fits); if (!f.why.empty()) e.set("why", f.why); if (f.pace > 0) e.set("pace", f.pace < 1 ? f.pace : std::round(f.pace)); }
        return e;
    };
    std::vector<std::string> ids; for (const char* i : {"small", "large"}) if (source(i)) ids.push_back(i); if (kQwen4.eyes.size) ids.push_back("eyes"); for (auto& n : others()) ids.push_back(n);
    const auto begins = [&](const std::string& id) { if (std::find(ids.begin(), ids.end(), id) == ids.end() && (busy == id || !begun(id).empty())) ids.push_back(id); }; for (auto& o : shelf()) begins(o.id); for (auto& [k, o] : s.known) begins(k); if (used == "own") ids.push_back("own");
    Json list = Json::array(), rack = Json::array(); for (auto& i : ids) list.a.push_back(entry(i));
    if (busy == "own" && !s.from.empty()) { uint64_t n = 0; for (auto& f : pieces(s.from)) n += size_of(f); if (used != "own") list.a.push_back(Json::object({{"id", "own"}, {"name", utf8(fs_path(s.from).stem())}, {"size", double(n)}, {"there", 0.0}, {"whole", false}, {"part", 0.0}, {"used", false}, {"ours", ours(s.from)}, {"where", s.from}, {"can", Json::array()}})); }
    for (const char* fits : {"yes", "slow", "no"}) for (auto& o : shelf()) if (Json e = entry(o.id); e.str("fits") == fits) { if (rack.a.empty() && fits[0] == 'y') e.set("best", true); rack.a.push_back(e); }
    Json disks = Json::array(); for (auto& d : drives()) if (d[0] != s.folder[0]) disks.a.push_back(Json::object({{"at", d[0] == places::models()[0] ? whole(places::models()) : d + "modelkaizo\\models"}, {"name", d.substr(0, 2)}, {"free", double(room(d))}}));
    Json r = Json::object({{"folder", s.folder}, {"usual", whole(places::models())}, {"drives", disks}, {"free", double(room(places::existing(s.folder)))}, {"list", list}, {"shelf", rack}, {"files", choices()}}); if (j) r.set("job", *j); if (!s.why.empty()) r.set("why", s.why); return r;
}
Json find(const Json& wish) {
    std::string words = wish.str("words"); if (const size_t a = words.find_first_not_of(" \t\r\n"); a == std::string::npos) throw std::runtime_error("探す言葉を入力してください。"); else words = words.substr(a, words.find_last_not_of(" \t\r\n") + 1 - a);
    if (words.size() > 200) throw std::runtime_error("探す言葉が長すぎます。モデルの名前の一部を入力してください。"); const Json* eyes = wish.find("eyes"); Json list = Json::array();
    try {
        for (auto& p : search_hub(words)) {
            const Offer o = offer_of(p, Source{p.repo, p.commit, p.licence, {{p.title() + ".gguf", 1, ""}}, 1}); if (eyes && eyes->b && !o.sees) continue;
            Json e = Json::object({{"repo", p.repo}, {"title", p.title()}, {"maker", p.maker()}, {"loads", p.loads}, {"likes", p.likes}, {"changed", p.changed}, {"locked", p.locked}, {"sees", o.sees}, {"page", "https://huggingface.co/" + p.repo}}); if (!p.licence.empty()) e.set("licence", p.licence); if (p.weights > 0) e.set("params", p.weights); if (!o.thinks.empty()) e.set("thinks", o.thinks); if (!o.note.empty()) e.set("note", o.note);
            if (!p.family.empty()) { e.set("family", p.family); e.set("knows", p.known()); if (!p.known()) e.set("why", "この種類のモデル(" + p.family + ")は、まだ使えません。"); } if (p.locked) e.set("why", "配布元のページでの手続きが必要なため、ここからはダウンロードできません。"); list.a.push_back(e);
        }
    } catch (const std::exception& e) { return Json::object({{"list", Json::array()}, {"why", why_not(e)}}); }
    return Json::object({{"list", list}});
}
Json look(const Json& wish) {
    std::string at = wish.str("repo"); const size_t a = at.find_first_not_of(" \t\r\n"); at = a == std::string::npos ? "" : at.substr(a, at.find_last_not_of(" \t\r\n") + 1 - a); if (at.size() > 1000) at.clear();
    HubPage p; try { p = page_of(at); } catch (const std::exception& e) { return Json::object({{"files", Json::array()}, {"why", why_not(e)}}); }
    measure(); std::lock_guard<std::mutex> l(s.m); if (!s.opened) throw std::runtime_error("モデルを消したり足したりできるのは、start.batかstart.shで開いたときだけです。");
    const bool may = p.known() && !p.locked && !p.commit.empty(); const Pc here = pc(); Json files = Json::array(); std::string best; double most = 0; if (s.looked.size() > 500) s.looked.clear();
    Json r = Json::object({{"repo", p.repo}, {"commit", p.commit}, {"page", "https://huggingface.co/" + p.repo}, {"title", p.title()}, {"maker", p.maker()}, {"locked", p.locked}, {"knows", p.known()}}); if (!p.licence.empty()) r.set("licence", p.licence); if (!p.family.empty()) r.set("family", p.family);
    for (auto& x : p.files) {
        Offer o = offer_of(p, x); if (!o.thinks.empty()) r.set("thinks", o.thinks); for (auto& k : shelf()) if (k.source.repo == x.repo && k.source.files[0].path == x.files[0].path) o.id = k.id;
        const bool is = there(file(o.id)) && same(o.id, x); Json e = Json::object({{"path", x.files[0].path}, {"name", x.name()}, {"size", double(x.bytes())}, {"there", is}}); if (is) e.set("id", o.id); if (may) tell(e, o, here);
        const std::string no = may && !is ? checked(o.id, x) : ""; if (!no.empty()) e.set("fits", "no"), e.set("why", no); if (may && !is) { const std::string to = home(o.id); const uint64_t need = space_needed(x, to), room_ = room(places::existing(to)); if (room_ && room_ < need) e.set("missing", double(need - room_)); }
        if (may && no.empty()) { const std::string key = x.repo + " " + x.commit + " " + x.files[0].path; std::erase_if(s.looked, [&](auto& k) { return k.first == key; }); s.looked.push_back({key, o}); if (e.str("fits") == "yes" && !e.find("missing") && double(x.bytes()) > most && e.num("bits") <= 8) most = double(x.bytes()), best = x.files[0].path; }
        files.a.push_back(e);
    }
    r.set("files", files); if (!best.empty()) r.set("best", best);
    if (p.locked) r.set("why", "このモデルは、配布元のページでの手続きが必要なため、ここからはダウンロードできません。"); else if (!p.family.empty() && !p.known()) r.set("why", "この種類のモデル(" + p.family + ")は、まだ使えません。"); else if (p.files.empty()) r.set("why", "GGUF形式のファイルが見つかりませんでした。"); else if (!may) r.set("why", "モデルの種類が分からないので、ここからはダウンロードできません。");
    return r;
}
void change(const Json& wish) {
    std::unique_lock<std::mutex> l(s.m); const auto no = [](const std::string& why) { throw std::runtime_error(why); }; if (!s.opened) no("モデルを消したり足したりできるのは、start.batかstart.shで開いたときだけです。");
    const auto j = job_now(); const std::string busy = j ? j->str("id") : "", used = id_of(s.model); const bool mine = !s.step.empty();
    if (const Json* x = wish.find("stop"); x && x->b) {
        if (!j || j->str("step") == "waiting" || j->str("step") == "later") return;
        if (mine) { if (busy != "own") places::change_settings({{"model-fetch", ""}}); s.stop = true; } else if (busy == "eyes") eyes::change(Json::object({{"load", false}})); else other_model::change(Json::object({{"load", false}}));
        return;
    }
    if (const Json* x = wish.find("own")) { if (!busy.empty()) no("いまダウンロードか入れ替えをしているところです。終わるのを待つか、やめてからお試しください。"); s.why.clear(); return own(x->s); }
    if (const Json* x = wish.find("folder")) {
        if (!busy.empty()) no("いまダウンロードか入れ替えをしているところです。終わるのを待つか、やめてからお試しください。");
        const std::string at = x->s.find_first_not_of(" \t\r\n") == std::string::npos ? whole(places::models()) : folder_named(x->s); s.why.clear(); if (at == s.folder) return;
        Settings to{{"model-at", at == whole(places::models()) ? "" : at}}; keep_in_sight(to, s.folder); places::change_settings(to); return find_folder(places::settings());
    }
    if (const Json* x = wish.find("get")) {
        if (!busy.empty()) no("いまダウンロードか入れ替えをしているところです。終わるのを待つか、やめてからお試しください。"); const std::string key = x->str("repo") + " " + x->str("commit") + " " + x->str("path"); const auto i = std::find_if(s.looked.begin(), s.looked.end(), [&](auto& k) { return k.first == key; }); if (i == s.looked.end()) no("モデルのページをもう一度開いてから、ファイルを選んでください。");
        const Offer o = i->second; if (const std::string why = checked(o.id, o.source); !why.empty()) no(why);
        if (!there(file(o.id)) && !source(o.id)) { s.known[o.id] = o; try { places::change_settings({{"hub-" + o.id, o.kept().dump()}}); } catch (...) { s.known.erase(o.id); throw; } } l.unlock();
        try { return change(Json::object({{"load", o.id}})); } catch (...) { std::lock_guard<std::mutex> g(s.m); forget(o.id); throw; }
    }
    const std::string gone = wish.str("delete"), use = wish.str("use"), load = wish.str("load") + use, id = gone.empty() ? load : gone; if (id == "own" ? gone.empty() || used != "own" : id != "eyes" && !source(id) && !is_other(id)) no("そのモデルはありません。");
    if (!busy.empty() && (busy == id || !load.empty() || j->str("step") == "waiting")) no("いまダウンロードか入れ替えをしているところです。終わるのを待つか、やめてからお試しください。");
    s.why.clear(); const bool is = there(file(id)), now = is && (id == "eyes" ? !s.model.empty() && with_eyes() : id == used);
    if (!gone.empty()) {
        if (const Json* p = wish.find("part"); p && p->b) return remove_begun(id);
        if (!now) { if (!ours(file(id))) no("このファイルはmodelkaizoのフォルダの外にあるので、消しません。"); if (const auto o = other_model::state(); o && standard(id) && home(id) == parent(s.model)) { l.unlock(); return other_model::change(Json::object({{"drop", true}})); } return remove(id); }
        Settings to{{"model-gone", id}}; if (id != "eyes" && !get(places::settings(), "dir").size() && s.chats != whole(places::data().folder + "/chats")) to["dir"] = s.chats;  // conversations that lie beside the model are found by it
        places::change_settings(to); s.id = id; s.done = 0; s.left = 0; s.step = start_again(id == "eyes" ? "画像を見るためのファイルを消すため、始め直します。" : "モデルを消すため、始め直します。"); return;
    }
    if (!use.empty()) {
        if (!is || id == "eyes") no("そのモデルは、まだありません。"); if (now) return; if (const std::string t = in(home(id), read_of(file(id)).table); !read_of(file(id)).table.empty() && !there(t)) no("次のファイルも必要です: " + t);
        try_next(file(id)); s.id = id; s.done = 0; s.left = 0; s.step = start_again(called(id) + (standard(id) ? "のモデル" : "") + "に替えて、始め直します。"); return;
    }
    if (id != "eyes" && !source(id)) no("このモデルは自分で置いたファイルなので、ダウンロードできません。");
    if (!is && !s.model.empty() && id == "eyes" && eyes::state()) return eyes::change(Json::object({{"load", true}}));
    if (is && !ours(file(id))) no("このファイルはmodelkaizoのフォルダの外にあるので、入れ替えません。");
    if (const uint64_t m = missing(id, is)) { char b[160]; std::snprintf(b, sizeof b, "ディスクの空きが、あと%.1fGB足りません。%s", std::max(0.1, m / 1e9), is ? "先にいまのファイルを消すと、ダウンロードできます。" : ""); no(b); }
    if (source(id) && source(id)->bytes() > uint64_t(5) << 30 && !takes_large_files(places::existing(home(id)))) no("モデルを置くドライブには、大きなファイルを置けません(FAT32形式のドライブです)。");
    if (const Source* x = source(id); x && !is) { const std::string to = home(id); loading(*x, to); std::vector<std::string> fresh; for (auto& f : x->files) if (!there(in_folder(to, f))) fresh.push_back(in_folder("", f)); places::loading(to, x->name() + ".mkp", fresh); }
    places::change_settings({{"model-fetch", (is ? "again " : "") + id}}); begin(id, is);
}
}  // namespace mk::models_here
