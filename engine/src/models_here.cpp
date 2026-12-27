#include "models_here.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <map>
#include <mutex>
#include <stdexcept>
#include <thread>

#include "eyes.h"
#include "hub.h"
#include "other_model.h"
#include "pack.h"
#include "places.h"
#include "platform.h"
#include "update.h"
#include "way.h"

namespace fs = std::filesystem;
namespace mk::models_here {
namespace {
// Kept in the settings:
//   model-none=1    there is to be no model                      model-at=   the folder of the standard ones, if it is not the usual one
//   model-gone=ID   to be deleted by the next start              model-swap=ID   what has come into the folder kAgain is to take its place
//   model-fetch=ID  is being loaded; with "again " before it, beside the one that is there
//   loaded-NAME=   the folder outside ours to which the program itself has loaded that model
//   model-try=      a model to open from the next start on       model-trying=1  that is what is being done      model-before=   the one until then, if any
const char* const kAgain = "again";
constexpr uint64_t kPiece = 8 << 20;
struct { std::mutex m; bool opened = false; std::string model, chats, folder, id, step, why, from; bool again = false, stop = false; double done = 0, left = 0; uint64_t got = 0; std::function<void()> leave; } s;

using Settings = std::map<std::string, std::string>;
std::string get(const Settings& o, const char* k) { const auto i = o.find(k); return i == o.end() ? "" : i->second; }
bool there(const std::string& p) { std::error_code ec; return fs::exists(fs_path(p), ec); }
std::string in(const std::string& folder, const std::string& name) { return utf8(fs_path(folder) / fs_path(name)); }
std::string whole(const std::string& p) { return utf8(fs::absolute(fs_path(p)).lexically_normal()); }
std::string in_settings(const std::string& m) { return places::inside(m) ? utf8(fs_path(m).lexically_relative(fs_path(places::data().folder))) : m; }
const Source* source(const std::string& id) { const Source* r = id == "small" ? &kQwen4 : id == "large" ? &kQwen8 : nullptr; return r && !r->files.empty() ? r : nullptr; }
std::string id_of(const std::string& model) { if (model.empty()) return ""; const std::string n = utf8(fs_path(model).stem()); for (const char* i : {"small", "large"}) if (const Source* x = source(i); x && x->name() == n) return i; return "own"; }
std::string called(const std::string& id) { return id == "small" ? "軽量版" : id == "large" ? "8ビット版" : id == "eyes" ? "画像を見るためのファイル" : "モデル"; }
std::string file(const std::string& id) { return id == "own" ? s.model : id == "eyes" ? in(s.folder, "vision.gguf") : source(id) ? in(s.folder, source(id)->name() + ".mkp") : ""; }
std::string table_of(const std::string& m) { try { File f; f.open(m); return read_pack_dir(f).ngram_file; } catch (const std::exception&) { return ""; } }

std::vector<std::string> begun(const std::string& id) {  // of an unfinished download, also of one beside the model
    std::vector<std::string> r; std::error_code ec; const Source* x = source(id);
    for (const std::string& d : {s.folder, in(s.folder, kAgain)}) for (auto& e : fs::directory_iterator(fs_path(d), ec)) {
        const std::string n = utf8(e.path().filename()); if (e.is_directory(ec)) continue;
        bool its = id == "eyes" ? n == "vision.gguf.part" : x && (n.starts_with(x->name() + ".mkp.part") || n.starts_with(x->name() + ".mkp.piece-"));
        if (x) for (auto& f : x->files) its |= n == in_folder("", f) + ".part" || (d != s.folder && n == in_folder("", f));
        if (d != s.folder) its |= id == "eyes" ? n == "vision.gguf" : x && n == x->name() + ".mkp";
        if (its) r.push_back(utf8(e.path()));
    }
    return r;
}
void remove(const std::string& id) {  // throws if it cannot
    const std::string at = file(id); if (at.empty() || !ours(at)) return;
    if (const Source* x = source(id)) {  // the table, unless another model here reads it; the model last, so that this can be done again
        std::error_code ec; bool read = false; for (auto& e : fs::directory_iterator(fs_path(s.folder), ec)) if (e.path().extension() == ".mkp" && utf8(e.path().filename()) != x->name() + ".mkp") { const std::string t = table_of(utf8(e.path())); for (auto& f : x->files) read |= !t.empty() && t == in_folder("", f); }
        if (!read) for (auto& f : x->files) fs::remove(fs_path(in_folder(s.folder, f)));
    }
    fs::remove(fs_path(at)); gone(at);
}
void remove_begun(const std::string& id) { for (auto& p : begun(id)) fs::remove(fs_path(p)); std::error_code ec; fs::remove(fs_path(in(s.folder, kAgain)), ec); }  // the folder only if it is empty
void swap(const std::string& id) {  // table first; what is left there after a power cut comes the next time
    const std::string from = in(s.folder, kAgain); std::vector<std::string> names; if (const Source* x = source(id)) { for (auto& f : x->files) names.push_back(in_folder("", f)); names.push_back(x->name() + ".mkp"); } else names = {"vision.gguf"};
    for (auto& n : names) if (there(in(from, n))) replace_file(in(from, n), in(s.folder, n));
    std::error_code ec; fs::remove(fs_path(from), ec);
}
uint64_t missing(const std::string& id, bool again) {
    const std::string to = again ? in(s.folder, kAgain) : s.folder; const Source* x = source(id);
    const uint64_t need = x ? (!again && there(file(id)) ? 0 : space_needed(*x, to)) : kQwen4.eyes.size - std::min(kQwen4.eyes.size, size_of(in(to, "vision.gguf.part"))) + (uint64_t(200) << 20), is = room(places::existing(to)); return is && is < need ? need - is : 0;
}
// A file of his own, as typed, pasted or chosen from those in our folder: "FILE" with quotes, ~/FILE, or its name there.
fs::path named(std::string p) {
    const size_t a = p.find_first_not_of(" \t\r\n"), z = p.find_last_not_of(" \t\r\n"); p = a == std::string::npos ? "" : p.substr(a, z - a + 1); if (p.size() > 1 && (p[0] == '"' || p[0] == '\'') && p.back() == p[0]) p = p.substr(1, p.size() - 2);
    if (p.empty()) throw std::runtime_error("ファイルの場所を入力してください。"); if (const char* home = std::getenv("HOME"); home && p.starts_with("~/")) p = home + p.substr(1);
    return fs::absolute(fs_path(s.folder) / fs_path(p)).lexically_normal();
}
bool is_model(const fs::path& p) { std::string e = utf8(p.extension()); for (char& c : e) c = (char)std::tolower((unsigned char)c); return e == ".mkp" || e == ".gguf"; }
// Those in our folder that can be chosen: no standard one, no part of another, and not the one in use
Json choices() {
    std::vector<std::string> all, no{utf8(fs_path(s.model).filename()), "vision.gguf"}; std::error_code ec; for (const char* i : {"small", "large"}) if (const Source* x = source(i)) { no.push_back(x->name() + ".mkp"); for (auto& f : x->files) no.push_back(in_folder("", f)); }
    for (auto& e : fs::directory_iterator(fs_path(s.folder), ec)) if (is_model(e.path()) && e.is_regular_file(ec)) all.push_back(utf8(e.path().filename()));
    for (auto& n : all) if (n.ends_with(".mkp")) no.push_back(table_of(in(s.folder, n))); else { const auto l = pieces(n); no.insert(no.end(), l.begin() + 1, l.end()); if (there(in(s.folder, packed_name(l[0])))) no.push_back(l[0]); }
    std::sort(all.begin(), all.end()); Json r = Json::array(); for (auto& n : all) if (std::find(no.begin(), no.end(), n) == no.end()) r.a.push_back(n); return r;
}
void try_next(const std::string& model) {  // from the next start on; if it does not open, the one of now comes back
    Settings to{{"model-try", in_settings(model)}, {"model-before", s.model.empty() ? "" : in_settings(s.model)}};
    if (!s.model.empty() && s.folder != whole(utf8(fs_path(model).parent_path()))) { if (id_of(s.model) != "own" && !places::inside(s.folder)) to["model-at"] = s.folder; if (get(places::settings(), "dir").empty() && s.chats != whole(places::data().folder + "/chats")) to["dir"] = s.chats; }  // where the standard ones are, and conversations that lie beside a model: both are found by the one in use
    places::change_settings(to);
}
std::string start_again(const std::string& why) { const bool does = update::again(why); if (does && s.leave) s.leave(); return does ? "waiting" : "later"; }

void run() {
    std::string id, to; bool again; { std::lock_guard<std::mutex> l(s.m); id = s.id; again = s.again; to = again ? in(s.folder, kAgain) : s.folder; }
    const auto stopped = [] { std::lock_guard<std::mutex> l(s.m); return s.stop; };
    Way way = source(id) ? Way(*source(id)) : Way(kQwen4.eyes.size, kQwen4.eyes.size, 0);
    const Tell tell = [&](const Progress& p) {
        std::lock_guard<std::mutex> l(s.m); if (s.stop) throw Stopped("");
        if (p.step == Progress::Loading && p.rate > 0) s.why.clear();
        s.step = p.step == Progress::Checking || p.step == Progress::Converting ? "checking" : "loading"; way.at(p, now_s()); s.done = way.done; s.left = way.left; s.got = way.got;
    };
    try {
        fs::create_directories(fs_path(to));
        for (bool here = false; !here;) try { if (const Source* x = source(id)) fetch(*x, to, tell, kPiece); else fetch_eyes(to, tell); here = true; }
            catch (const Offline&) { { std::lock_guard<std::mutex> l(s.m); s.why = "つながらないので待っています。つながったら続きから始めます。"; } for (int i = 0; i < 600 * kWaits && !stopped(); i++) std::this_thread::sleep_for(std::chrono::milliseconds(100)); if (stopped()) throw; }
        std::lock_guard<std::mutex> l(s.m); const bool model = source(id) != nullptr; Settings to_keep{{"model-fetch", ""}};
        if (again) to_keep["model-swap"] = id; else if (model && s.model.empty()) to_keep["model-try"] = in_settings(file(id));  // beside another one it only lies there
        places::change_settings(to_keep); const bool used = again ? id == id_of(s.model) || (id == "eyes" && !s.model.empty()) : model == s.model.empty();
        if (used) s.step = start_again(called(id) + "を使えるようにして、始め直します。"); else { if (again) { swap(id); places::change_settings({{"model-swap", ""}}); } s.step.clear(); s.id.clear(); }
    } catch (const std::exception& e) { std::lock_guard<std::mutex> l(s.m); std::error_code ec; if (again) fs::remove(fs_path(to), ec); s.step.clear(); s.id.clear(); s.why = s.stop ? "" : why_not(e); try { places::change_settings({{"model-fetch", ""}}); } catch (const std::exception& x) { std::fprintf(stderr, "%s\n", x.what()); } }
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
    const fs::path p = named(typed); const std::string at = utf8(p); std::error_code ec; if (!fs::is_regular_file(p, ec)) throw std::runtime_error("ファイルが見つかりません: " + at);
    if (!is_model(p)) throw std::runtime_error("使えるのは、.gguf か .mkp で終わる名前のファイルです。"); if (at == s.model) throw std::runtime_error("そのモデルは、いま使っています。");
    std::string model = at; std::vector<std::string> files; const bool made = utf8(p.extension()).size() == 4;
    if (!made) { files = pieces(at); for (auto& f : files) if (!there(f)) throw std::runtime_error("次のファイルも必要です: " + f); model = packed_name(files[0]); }
    if (made || there(model)) {
        std::string table; try { File f; f.open(model); table = read_pack_dir(f).ngram_file; } catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); throw std::runtime_error("このファイルは、modelkaizoのモデルとして読めません: " + model); }
        if (const std::string t = in(utf8(fs_path(model).parent_path()), table); !table.empty() && !there(t)) throw std::runtime_error("次のファイルも必要です: " + t);
        try_next(model); s.id = "own"; s.from = model; s.done = s.left = 0; s.got = 0; s.step = start_again("選んだモデルに替えて、始め直します。"); return;
    }
    const std::string dir = utf8(p.parent_path()); uint64_t need = 0; for (auto& f : files) need += size_of(f) * 3 / 2; if (!places::writable(dir)) throw std::runtime_error("使える形に変えたものを同じフォルダに置きますが、このフォルダには書き込めません: " + dir);
    if (const uint64_t is = room(dir); is && is < need) { char b[128]; std::snprintf(b, sizeof b, "使える形に変えるには、ディスクの空きが、あと%.1fGB足りません。", std::max(0.1, double(need - is) / 1e9)); throw std::runtime_error(b); }
    if (need > uint64_t(5) << 30 && !takes_large_files(dir)) throw std::runtime_error("このファイルのあるドライブには、大きなファイルを置けません(FAT32形式のドライブです)。");
    s.id = "own"; s.from = at; s.step = "converting"; s.done = s.left = 0; s.got = 0; s.stop = false; places::arriving++; std::thread(make).detach();
}
void begin(const std::string& id, bool again) { s.id = id; s.again = again; s.step = "loading"; s.done = s.left = 0; s.got = 0; s.why.clear(); s.stop = false; places::arriving++; std::thread(run).detach(); }
void find_folder(const Settings& o) { const std::string id = id_of(s.model), at = get(o, "model-at"); s.folder = !s.model.empty() && id != "own" ? utf8(fs_path(whole(s.model)).parent_path()) : at.empty() ? places::models() : at; }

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
bool settle() {
    auto o = places::settings(); s.model = get(o, "model"); find_folder(o);
    if (const std::string id = get(o, "model-gone"); !id.empty()) try {
        remove(id); Settings to{{"model-gone", ""}};
        if (id != "eyes") { to["model"] = ""; to["model-none"] = "1"; if (!s.model.empty() && id == "own") s.model.clear(), find_folder(o); if (!s.model.empty() && id != "own" && !places::inside(s.folder)) to["model-at"] = s.folder; for (const char* k : {"model-load", "model-next", "model-tried", "model-old", "model-asked", "model-try", "model-trying", "model-before"}) to[k] = ""; for (const char* i : {"small", "large"}) if (i != id && source(i) && there(file(i))) to["model-try"] = in_settings(file(i)); }  // the other one, if it is there
        places::change_settings(to);
    } catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); s.why = called(id) + "を消せませんでした。ほかのプログラムが使っていないか確かめて、もう一度お試しください。"; places::change_settings({{"model-gone", ""}}); }
    if (const std::string id = get(o, "model-swap"); !id.empty()) try { swap(id); places::change_settings({{"model-swap", ""}}); } catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); s.why = called(id) + "を入れ替えられませんでした。次に開いたときに、もう一度入れ替えます。"; }
    o = places::settings();
    if (!get(o, "model-trying").empty()) { const std::string before = get(o, "model-before"); s.why = "替えたモデルでは始められなかったので、" + std::string(before.empty() ? "モデルなしで始めました。" : "元のモデルに戻しました。") + (id_of(s.model) == "own" ? "そのファイルは、modelkaizoで使えない種類か、壊れています。" : "もう一度ダウンロードすると直ることがあります。"); places::change_settings({{"model", before}, {"model-none", before.empty() ? "1" : ""}, {"model-trying", ""}, {"model-before", ""}}); }
    else if (const std::string to = get(o, "model-try"); !to.empty()) places::change_settings({{"model", to}, {"model-none", ""}, {"model-try", ""}, {"model-trying", "1"}});
    o = places::settings(); s.model = get(o, "model"); find_folder(o);
    if (!s.model.empty() && !there(s.model)) { std::printf("前に使ったモデルが見つかりません: %s\n", s.model.c_str()); if (get(o, "model-old").empty() || !there(in(s.folder, get(o, "model-old") + ".mkp"))) { s.why = "前に使ったモデルが見つかりません: " + s.model; return false; } }
    return get(o, "model-none").empty();
}
void opened(const std::string& model, const std::string& chats, const std::function<void()>& leave) {
    std::lock_guard<std::mutex> l(s.m); const auto o = places::settings(); s.opened = true; s.model = model.empty() ? "" : whole(model); s.chats = whole(chats); s.leave = leave; find_folder(o);
    if (std::string f = get(o, "model-fetch"); !f.empty()) { const bool again = f.starts_with("again "); if (again) f = f.substr(6); if (source(f) || f == "eyes") begin(f, again); }
}
void works() { try { if (!get(places::settings(), "model-trying").empty()) places::change_settings({{"model-trying", ""}, {"model-before", ""}}); } catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); } }

std::optional<Json> job() { std::lock_guard<std::mutex> l(s.m); return s.opened ? job_now() : std::nullopt; }
Json state() {
    std::lock_guard<std::mutex> l(s.m); if (!s.opened) throw std::runtime_error("モデルを消したり足したりできるのは、start.batかstart.shで開いたときだけです。");
    Json list = Json::array(); const std::string used = id_of(s.model); const auto j = job_now(); const std::string busy = j ? j->str("id") : "";
    for (const std::string id : {"small", "large", "eyes", "own"}) {
        const Source* x = source(id); if (id == "own" ? used != "own" : id == "eyes" ? !kQwen4.eyes.size : !x) continue;
        const std::string at = file(id); const bool is = there(at), mine = ours(at), now = is && (id == "eyes" ? !s.model.empty() : id == used); uint64_t size = is ? size_of(at) : 0, part = 0;
        if (is && x) for (auto& f : x->files) size += size_of(in_folder(s.folder, f)); for (auto& p : begun(id)) part += size_of(p);
        Json can = Json::array(); if (busy != id) { if (is) can.a.push_back(mine ? "delete" : now ? "forget" : ""); if (part) can.a.push_back("part"); if (busy.empty() && id != "own") { if (!is) can.a.push_back("load"); else if (mine) can.a.push_back("again"); } if (is && x && !now && busy.empty()) can.a.push_back("use"); std::erase_if(can.a, [](auto& c) { return c.s.empty(); }); }
        Json e = Json::object({{"id", id}, {"name", id == "eyes" ? "vision.gguf" : utf8(fs_path(at).stem())}, {"size", double(x ? x->bytes() : id == "eyes" ? kQwen4.eyes.size : size)}, {"there", double(size)}, {"whole", is}, {"part", double(part)}, {"used", now}, {"ours", mine}, {"where", at}, {"can", can}});
        if (id != "own" && busy != id) if (const uint64_t m = missing(id, is)) e.set("missing", double(m));
        list.a.push_back(e);
    }
    if (busy == "own" && !s.from.empty()) { uint64_t n = 0; for (auto& f : pieces(s.from)) n += size_of(f); list.a.push_back(Json::object({{"id", "own"}, {"name", utf8(fs_path(s.from).stem())}, {"size", double(n)}, {"there", 0.0}, {"whole", false}, {"part", 0.0}, {"used", false}, {"ours", ours(s.from)}, {"where", s.from}, {"can", Json::array()}})); }
    Json r = Json::object({{"folder", s.folder}, {"free", double(room(places::existing(s.folder)))}, {"list", list}, {"files", choices()}}); if (j) r.set("job", *j); if (!s.why.empty()) r.set("why", s.why); return r;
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
    const std::string gone = wish.str("delete"), use = wish.str("use"), load = wish.str("load") + use, id = gone.empty() ? load : gone; if (id == "own" ? gone.empty() || used != "own" : id != "eyes" && !source(id)) no("そのモデルはありません。");
    if (!busy.empty() && (busy == id || !load.empty() || j->str("step") == "waiting")) no("いまダウンロードか入れ替えをしているところです。終わるのを待つか、やめてからお試しください。");
    s.why.clear(); const bool is = there(file(id)), now = is && (id == "eyes" ? !s.model.empty() : id == used);
    if (!gone.empty()) {
        if (const Json* p = wish.find("part"); p && p->b) return remove_begun(id);
        if (!now) { if (!ours(file(id))) no("このファイルはmodelkaizoのフォルダの外にあるので、消しません。"); if (const auto o = other_model::state(); o && source(id)) { l.unlock(); return other_model::change(Json::object({{"drop", true}})); } return remove(id); }
        Settings to{{"model-gone", id}}; if (id != "eyes" && !get(places::settings(), "dir").size() && s.chats != whole(places::data().folder + "/chats")) to["dir"] = s.chats;  // conversations that lie beside the model are found by it
        places::change_settings(to); s.id = id; s.done = 0; s.left = 0; s.step = start_again(id == "eyes" ? "画像を見るためのファイルを消すため、始め直します。" : "モデルを消すため、始め直します。"); return;
    }
    if (!use.empty()) {
        if (!is || !source(id)) no("そのモデルは、まだありません。"); if (now) return;
        try_next(file(id)); s.id = id; s.done = 0; s.left = 0; s.step = start_again(called(id) + "のモデルに替えて、始め直します。"); return;
    }
    if (!is && !s.model.empty() && id == "eyes" && eyes::state()) return eyes::change(Json::object({{"load", true}}));
    if (is && !ours(file(id))) no("このファイルはmodelkaizoのフォルダの外にあるので、入れ替えません。");
    if (const uint64_t m = missing(id, is)) { char b[160]; std::snprintf(b, sizeof b, "ディスクの空きが、あと%.1fGB足りません。%s", std::max(0.1, m / 1e9), is ? "先にいまのファイルを消すと、ダウンロードできます。" : ""); no(b); }
    if (source(id) && source(id)->bytes() > uint64_t(5) << 30 && !takes_large_files(places::existing(s.folder))) no("モデルを置くドライブには、大きなファイルを置けません(FAT32形式のドライブです)。");
    if (const Source* x = source(id); x && !is) { loading(*x, s.folder); std::vector<std::string> fresh; for (auto& f : x->files) if (!there(in_folder(s.folder, f))) fresh.push_back(in_folder("", f)); places::loading(s.folder, x->name() + ".mkp", fresh); }
    places::change_settings({{"model-fetch", (is ? "again " : "") + id}}); begin(id, is);
}
}  // namespace mk::models_here
