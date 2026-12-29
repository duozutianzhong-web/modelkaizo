#include "other_model.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <map>
#include <mutex>
#include <stdexcept>
#include <thread>

#include "bench_pc.h"
#include "hub.h"
#include "models_here.h"
#include "pack.h"
#include "places.h"
#include "platform.h"
#include "update.h"
#include "way.h"

namespace fs = std::filesystem;
namespace mk::other_model {
bool kBySelf = false;
// What one token of text costs with 5 GB of RAM, measured on one PC with 4 cores: read from the disk, and computed beside that; the small one, the one with 8 bits.
constexpr struct { double read, work; } kToken[] = {{64e6, 0.06}, {380e6, 0.07}};
namespace {
constexpr bool kNewGetLarge = false;  // until its speed on PCs with 8 GB of RAM is known
constexpr uint64_t kPiece = 8 << 20;  // small ones, as the chat has the RAM
struct { std::mutex m; int now = -1; std::string folder, step, why, old; double done = 0, left = 0, looked = 0; uint64_t have = 0, need = 0, got = 0; int asked = 0; bool stop = false, self = false; double reads = 0; } s;  // looked: when have and need were right

const Source& source(int i) { return i ? kQwen8 : kQwen4; }
const char* called(int i) { return i ? "8ビット版" : "軽量版"; }
int which(const std::string& name) { for (int i : {0, 1}) if (!source(i).files.empty() && name == source(i).name()) return i; return -1; }
std::string file(const std::string& folder, const std::string& name) { return utf8(fs_path(folder) / fs_path(name + ".mkp")); }
std::string folder_of(const std::string& model) { return utf8(fs::absolute(fs_path(model)).lexically_normal().parent_path()); }
std::string get(const std::map<std::string, std::string>& o, const char* k) { const auto i = o.find(k); return i == o.end() ? "" : i->second; }
bool there(const std::string& path) { std::error_code ec; return fs::exists(fs_path(path), ec); }
std::string in_settings(const std::string& m) { return places::inside(m) ? utf8(fs_path(m).lexically_relative(fs_path(places::data().folder))) : m; }  // see remember()

// A model, and the table beside it unless another one here reads it, too. Only of these two, and only what we have put there.
void drop(const std::string& folder, const std::string& name) {
    const int i = which(name); if (i < 0 || !models_here::ours(file(folder, name))) return;
    const auto table = [](const std::string& m) { try { File f; f.open(m); return read_pack_dir(f).ngram_file; } catch (const std::exception&) { return std::string(); } };
    const std::string mine = file(folder, name); std::error_code ec; bool used = false;
    for (auto& e : fs::directory_iterator(fs_path(folder), ec)) if (e.path().extension() == ".mkp" && e.path() != fs_path(mine)) used |= table(utf8(e.path())) != "" && std::any_of(source(i).files.begin(), source(i).files.end(), [&](auto& f) { return in_folder("", f) == table(utf8(e.path())); });
    if (!used) for (auto& f : source(i).files) fs::remove(fs_path(in_folder(folder, f)), ec);
    if (there(mine)) fs::remove(fs_path(mine)), models_here::gone(mine);  // last: as long as it is there this can be done again
}
void finish() {  // with the lock held, or before anybody else is there
    try { const std::string name = get(places::settings(), "model-drop"); if (name.empty()) return; if (name != source(s.now).name()) drop(s.folder, name); s.looked = 0; places::change_settings({{"model-drop", ""}}); } catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); }  // the next start tries again
}
void run() {
    const Source& to = source(!s.now);
    const auto stopped = [] { std::lock_guard<std::mutex> l(s.m); return s.stop; };
    try {
        if (const std::string at = file(s.folder, to.name()); get(places::settings(), "model-doubt") == to.name()) {
            { std::lock_guard<std::mutex> l(s.m); s.step = "checking"; }
            bool good = there(at); try { if (good) verify_pack(at); } catch (const std::exception& e) { good = false; std::fprintf(stderr, "%s\n", e.what()); }
            if (stopped()) throw Stopped("");
            if (!good) fs::remove(fs_path(at));
            places::change_settings({{"model-doubt", ""}});
        }
        Way way(to); for (bool here = false; !here;) try { fetch(to, s.folder, [&](const Progress& p) {
            std::lock_guard<std::mutex> l(s.m); if (s.stop) throw Stopped("");
            if (p.step == Progress::Loading && p.rate > 0) s.why.clear();
            s.step = p.step == Progress::Checking || p.step == Progress::Converting ? "checking" : "loading"; way.at(p, now_s()); s.done = way.done; s.left = way.left; s.got = way.got;
        }, kPiece); here = true; } catch (const Offline&) { { std::lock_guard<std::mutex> l(s.m); s.why = "つながらないので待っています。つながったら続きから始めます。"; } for (int i = 0; i < 600 * kWaits && !stopped(); i++) std::this_thread::sleep_for(std::chrono::milliseconds(100)); if (stopped()) throw; }  // it goes on once there is a connection again, if that takes the night
        std::lock_guard<std::mutex> l(s.m); places::change_settings({{"model-load", ""}, {"model-next", to.name()}}); s.step = update::again(std::string(called(!s.now)) + "のモデルに替えて、始め直します。") ? "waiting" : "later";
    } catch (const std::exception& e) {  // only what the end of the program interrupts goes on by itself: a fault would load all of it at every start
        std::lock_guard<std::mutex> l(s.m); s.step = "offered"; s.why = s.stop ? "" : why_not(e); try { places::change_settings({{"model-load", ""}}); } catch (const std::exception& x) { std::fprintf(stderr, "%s\n", x.what()); }
    }
    { std::lock_guard<std::mutex> l(s.m); s.looked = 0; } places::arriving--;
}
// Why it cannot be fetched; empty if it can, or is there already.
std::string obstacle(const Source& to) {
    if (there(file(s.folder, to.name()))) return "";
    const uint64_t need = space_needed(to, s.folder), is = room(s.folder); if (is < need) { char b[96]; std::snprintf(b, sizeof b, "ディスクの空きが、あと%.1fGB足りません。", std::max(0.1, double(need - is) / 1e9)); return b; }
    return need > uint64_t(5) << 30 && !takes_large_files(s.folder) ? "モデルのあるドライブには、大きなファイルを置けません(FAT32形式のドライブです)。" : "";
}
void expect(const Source& to) {  // its files, as ours
    if (there(file(s.folder, to.name()))) return;
    models_here::loading(to, s.folder); std::vector<std::string> fresh; for (auto& f : to.files) if (const std::string n = in_folder("", f); !there(in_folder(s.folder, f))) fresh.push_back(n); places::loading(s.folder, to.name() + ".mkp", fresh);
}
void begin() { s.step = "loading"; s.done = s.left = 0; s.got = 0; s.why.clear(); s.stop = false; places::arriving++; std::thread(run).detach(); }
}  // namespace

const Source& for_new(const std::string& folder) {
    if (!kNewGetLarge || kQwen8.files.empty()) return kQwen4;
    const std::string at = places::existing(folder); if (there(file(folder, kQwen8.name())) || room(at) >= space_needed(kQwen8, folder) + kQwen8.eyes.size) return kQwen8;
    std::printf("\n%sのモデル(%.0fGB)には空きが足りないので、%s(%.0fGB)にします。あとから「設定」で替えられます。\n", called(1), kQwen8.bytes() / 1e9, called(0), kQwen4.bytes() / 1e9); return kQwen4;
}

std::string to_open(const std::string& model) {
    const auto o = places::settings(); const std::string folder = folder_of(model), next = get(o, "model-next"), tried = get(o, "model-tried"), old = get(o, "model-old");
    if (!old.empty() && there(file(folder, old)) && (!tried.empty() || std::atoi(get(o, "model-asked").c_str()) > 1)) {
        const std::string back = file(folder, old); places::change_settings({{"model", in_settings(back)}, {"model-next", ""}, {"model-tried", ""}, {"model-old", ""}, {"model-asked", ""}, {"model-doubt", source(!which(old)).name()}});
        s.why = std::string(called(!which(old))) + (tried.empty() ? "は返事の途中で2回止まったので、" : "では始められなかったので、") + "元のモデルに戻しました。届いたファイルは残してあります。"; update::same_version(); std::printf("%s\n", s.why.c_str()); return back;
    }
    if (next.empty()) return model;
    const std::string to = file(folder, next); if (!there(to)) { places::change_settings({{"model-next", ""}}); return model; }
    places::change_settings({{"model-next", ""}, {"model-tried", next}, {"model-old", utf8(fs_path(model).stem())}, {"model-asked", ""}}); return to;
}
void opened(const std::string& model) {
    std::lock_guard<std::mutex> l(s.m); s.now = which(utf8(fs_path(model).stem())); if (s.now < 0 || source(!s.now).files.empty()) { s.now = -1; return; }
    s.folder = folder_of(model); s.step = "offered"; const auto o = places::settings(); s.old = get(o, "model-old"); s.asked = std::atoi(get(o, "model-asked").c_str()); finish();
    const Source& to = source(!s.now); const bool goes_on = get(o, "model-load") == to.name(); s.self = get(o, "model-self") == "1" && goes_on; if (goes_on) return begin();
    if (kBySelf && !s.now && s.old.empty() && !o.count("model-self") && obstacle(to).empty()) try { expect(to); places::change_settings({{"model-load", to.name()}, {"model-self", "1"}}); s.self = true; begin(); } catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); }
}
void works() { std::lock_guard<std::mutex> l(s.m); if (s.now >= 0 && !s.old.empty()) try { places::change_settings({{"model-tried", ""}}); } catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); } }
void asked() { std::lock_guard<std::mutex> l(s.m); if (s.now >= 0 && !s.old.empty()) try { places::change_settings({{"model-asked", std::to_string(++s.asked)}}); } catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); } }
void ended(bool whole) {
    std::lock_guard<std::mutex> l(s.m); if (s.now < 0 || s.old.empty()) return;
    try { s.asked = 0; if (!whole) return places::change_settings({{"model-asked", ""}}); places::change_settings({{"model-asked", ""}, {"model-old", ""}, {"model-drop", s.old}}); s.old.clear(); s.why.clear(); finish(); } catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); }
}

std::optional<Json> state() {
    std::lock_guard<std::mutex> l(s.m); if (s.now < 0) return {};
    Json sizes = Json::array(); for (int i : {0, 1}) sizes.a.push_back(Json(double(source(i).bytes()))); Json j = Json::object({{"now", s.now}, {"sizes", sizes}, {"step", s.step}}); const Source& to = source(!s.now);
    if (s.step == "loading" || s.step == "checking") { j.set("done", s.done); j.set("got", double(s.got)); if (s.left > 0) j.set("left", s.left); if (s.self) j.set("self", true); }
    else if (s.step == "offered") {
        if (now_s() - s.looked > 20) { const bool here = there(file(s.folder, to.name())); s.have = here ? to.bytes() : loaded_before(to, s.folder); s.need = here ? 0 : space_needed(to, s.folder); s.looked = now_s(); }
        j.set("have", double(s.have)); if (const uint64_t is = room(s.folder); is < s.need) j.set("missing", double(s.need - is));
    }
    if (!s.now && s.reads > 0) { Json pace = Json::array(); for (bool large : {false, true}) pace.a.push_back(Json(other_model::pace(large, s.reads))); j.set("reads", s.reads); j.set("pace", pace); }
    if (!s.why.empty()) j.set("why", s.why);
    if (!s.old.empty()) j.set("old", true);
    if (!models_here::ours(file(s.folder, s.old.empty() ? source(s.now).name() : s.old))) j.set("stays", true);
    return j;
}
double pace(bool large, double reads) { const auto& t = kToken[large]; return 1 / (t.read / reads + t.work); }
void measure() {
    std::string path; { std::lock_guard<std::mutex> l(s.m); if (s.now || s.reads > 0) return; path = file(s.folder, source(0).name()); }
    constexpr size_t kRead = 3300000 / kPage * kPage; File f; f.open(path, true); if (f.size() < 4 * kRead) return;  // as large as an expert with 8 bits, as many at once as the engine reads
    const auto r = measure_reads(f, kRead, {16}, 0.4); std::lock_guard<std::mutex> l(s.m); if (!r.empty()) s.reads = r[0].rate;
}
void change(const Json& wish) {
    const Json* load = wish.find("load"); std::lock_guard<std::mutex> l(s.m);
    if (const Json* d = wish.find("drop"); d && d->b && s.now >= 0 && s.step == "offered") {
        const Source& no = source(!s.now); std::error_code ec; if (const std::string at = file(s.folder, no.name()); there(at) && !models_here::ours(at)) throw std::runtime_error("このファイルはmodelkaizoのフォルダの外にあるので、消しません。"); places::change_settings({{"model-old", ""}, {"model-asked", ""}, {"model-self", "0"}, {"model-drop", no.name()}}); s.old.clear(); s.why.clear(); s.looked = 0;
        std::vector<fs::path> begun; for (auto& e : fs::directory_iterator(fs_path(s.folder), ec)) if (const std::string n = utf8(e.path().filename()), m = no.name() + ".mkp."; n.starts_with(m + "part") || n.starts_with(m + "piece-")) begun.push_back(e.path());
        for (auto& p : begun) fs::remove(p, ec);
        for (auto& f : no.files) fs::remove(fs_path(in_folder(s.folder, f) + ".part"), ec);
        return finish();
    }
    if (!load || load->type != Json::Bool || s.now < 0) throw std::runtime_error("いまは、モデルを替えられません。");
    const bool runs = s.step == "loading" || s.step == "checking"; if (!load->b) { if (runs) { places::change_settings({{"model-load", ""}, {"model-self", "0"}}); s.stop = true; } return; }
    if (runs) { places::change_settings({{"model-load", source(!s.now).name()}, {"model-self", "0"}}); s.stop = s.self = false; } if (s.step != "offered") return;
    const Source& to = source(!s.now); if (const std::string no = obstacle(to); !no.empty()) throw std::runtime_error(no);
    expect(to);
    places::change_settings({{"model-load", to.name()}, {"model-self", "0"}, {"model-old", ""}, {"model-asked", ""}}); s.old.clear(); s.self = false; begin();
}
}  // namespace mk::other_model
