#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "bench_pc.h"
#include "chat.h"
#include "check.h"
#include "decode.h"
#include "eyes.h"
#include "models_here.h"
#include "other_model.h"
#include "gpu_check.h"
#include "graphics.h"
#include "hub.h"
#include "pc_limits.h"
#include "machine/pc.h"
#include "model.h"
#include "pack.h"
#include "places.h"
#include "platform.h"
#include "server.h"
#include "start.h"
#include "update.h"
#include "vision.h"

using namespace mk;

namespace {
struct Args {
    std::vector<std::string> pos; std::map<std::string, std::string> opt;
    explicit Args(const std::vector<std::string>& v) { for (size_t i = 2; i < v.size(); i++) { const std::string& a = v[i]; if (a.rfind("--", 0) == 0) { auto e = a.find('='); if (e == std::string::npos) opt[a.substr(2)] = i + 1 < v.size() && v[i + 1].rfind("--", 0) ? v[++i] : "1"; else opt[a.substr(2, e - 2)] = a.substr(e + 1); } else pos.push_back(a); } }
    std::string s(const char* k, const char* d = "") const { auto i = opt.find(k); return i == opt.end() ? d : i->second; }
    double f(const char* k, double d) const { auto i = opt.find(k); return i == opt.end() ? d : std::atof(i->second.c_str()); }
};
Options options(const Args& a) {
    Options o; o.path = a.pos.at(0); o.draft = a.f("draft", 1) != 0; o.ram = uint64_t(a.f("ram", 0) * 1e9); o.threads = (int)a.f("threads", 0); o.io_threads = (int)a.f("io", 8); o.spare = a.s("spare", "off") != "off";
    o.max_batch = (int)a.f("batch", 2048); o.context = (int64_t)a.f("ctx", 32768); o.kv_ram = uint64_t(a.f("kvram", 100) * 1048576);
    if (const std::string g = a.s("gpu", "off"); g != "off") { o.card = a.s("gpu-card").empty() ? kAnyCard : (int)a.f("gpu-card", 0); if (g != "on") o.card_memory = uint64_t(a.f("gpu", 0) * 1e9); }  // --gpu on|off|GB of its memory [--gpu-card NUMBER]
    return o;
}
std::vector<int> read_ids(const Args& a) {
    std::vector<int> ids; if (FILE* f = std::fopen(a.s("ids").c_str(), "r")) { int x; while (std::fscanf(f, "%d", &x) == 1) ids.push_back(x); std::fclose(f); }
    if (ids.empty()) throw std::runtime_error("--ids FILE is missing or empty");
    return ids;
}
Secret relay_key() { return Door::kept(Door::profile(), "relay", "中継のための鍵のファイルを読めません", "中継のリンクは作り直しになります。"); }  // of this PC, not of a person
std::string relay_address() { return hex(public_key(relay_key()).data(), 32); }
int argmax(const float* l, int n) { return int(std::max_element(l, l + n) - l); }
void report(Model& m, State* st, const char* what, int n, double s, double cpu) {
    auto& t = m.time; auto& w = m.ws->stats; const double k = 1000.0 / n;
    std::printf("%s: %d tokens, %.2f tok/s (%.1f ms/token)\n  ms/token: linear %.1f  attention %.1f  moe %.1f  mix %.1f  ngram %.1f  head %.1f  embed %.1f  weights %.1f  (of these waiting for SSD %.1f)\n",
        what, n, n / s, s * k, t.linear * k, t.attn * k, t.moe * k, t.mix * k, t.ple * k, t.head * k, t.embed * k, t.load * k, t.io_wait * k);
    std::printf("  experts: %.1f%% from RAM, %.1f MB read per token; %.0f ms of processor time per token; peak RSS %.2f GB\n", 100.0 * w.hits / std::max<uint64_t>(1, w.hits + w.misses), w.bytes_read / 1e6 / n, cpu * k, peak_rss_bytes() / 1e9);
    if (st && st->disk()) { auto& v = *st->disk(); std::printf("  attention memory: %lld tokens held, %.1f blocks and %.1f reads from SSD per token, waiting %.1f ms\n", (long long)st->mem_len, double(v.misses) / n, double(v.reads) / n, v.wait_s * k); v = {}; }
    if (m.card) { if (const std::string l = m.card->did.line(s); !l.empty()) std::printf("  %s\n", l.c_str()); m.card->did = {}; }
    t = {}; w = {};
}
}  // namespace

#ifdef MK_UPDATE_TRIAL
// Only in the program for tests, which is never published: small models in the place of the standard ones. "REPO COMMIT PATH SIZE SHA256 PATH SIZE SHA256", of the model and of what it sees with; MK_STANDARD8 the same for the one with 8 bits. MK_ROOM: bytes that the disk is to have free. MK_WAITS, MK_BY_SELF: see kWaits, kBySelf.
static void other_standard() {
    const auto put = [](const char* name, Source& to) { const char* e = std::getenv(name); if (!e) return false; std::istringstream in(e); Source s; Remote f{"", 0, ""}; in >> s.repo >> s.commit >> f.path >> f.size >> f.sha256 >> s.eyes.path >> s.eyes.size >> s.eyes.sha256; s.files = {f}; s.packed = f.size * 3 / 2; to = s; return true; };
    if (put("MK_STANDARD", kQwen4) && !put("MK_STANDARD8", kQwen8)) kQwen8 = {};
    if (const char* e = std::getenv("MK_ROOM")) kRoom = std::strtoull(e, nullptr, 10);
    if (const char* e = std::getenv("MK_WAITS")) kWaits = std::atof(e);
    other_model::kBySelf = std::getenv("MK_BY_SELF") != nullptr;
}
// Cards that are not there.
static bool trial_cards() { const char* e = std::getenv("MK_CARDS"); if (!e) return false; if (!std::strcmp(e, "breaks")) std::abort(); std::printf("%s\n", e); return true; }
// MK_CARD_BREAKS: "opens" ends the program where a driver could, FILE has the card fail once there is such a file.
static void card_opens(const Options& o) { const char* e = std::getenv("MK_CARD_BREAKS"); if (e && o.card != kNoCard && !std::strcmp(e, "opens")) std::_Exit(3); }
static void card_works(Model& m) { const char* e = std::getenv("MK_CARD_BREAKS"); if (e && m.card) std::thread([&m, f = std::string(e)] { while (!std::filesystem::exists(fs_path(f))) std::this_thread::sleep_for(std::chrono::milliseconds(20)); m.lose_card("the graphics card failed: run (-4)"); }).detach(); }
#else
static void card_opens(const Options&) {}
static void card_works(Model&) {}
static void other_standard() {}
static bool trial_cards() { return false; }
#endif
int main(int argc, char** argv) try {
    start_program(); other_standard(); const auto args = utf8_args(argc, argv); const std::string cmd = args.size() > 1 ? args[1] : "start"; Args a(args);
    if (!a.s("data").empty()) places::data(a.s("data"));
    const bool named = !a.s("dir").empty();  // whoever starts it says where the conversations are
    if (cmd == "pack") {
        if (a.pos.size() < 2) throw std::runtime_error("usage: modelkaizo pack OUT.mkp IN.gguf\nOf a model split as NAME-00001-of-00003.gguf one file is enough: the others are found next to it.");
        Working working; double t = now_s(); write_pack({a.pos.begin() + 1, a.pos.end()}, a.pos[0], (int)std::thread::hardware_concurrency());
        std::printf("done in %.0f s\n", now_s() - t); return 0;
    }
    if (cmd == "check") {  // IN.gguf [...] [--ram GB] [--json 1]
        if (a.pos.empty()) throw std::runtime_error("usage: modelkaizo check IN.gguf [--ram GB]");
        const Json r = check_model(a.pos, uint64_t(a.f("ram", 0) * 1e9)); std::printf("%s\n", a.f("json", 0) ? r.dump().c_str() : describe(r).c_str()); return r.find("problems")->a.empty() ? 0 : 1;
    }
    if (cmd == "cards") return trial_cards() ? 0 : graphics::print_cards();
    if (cmd == "gpu") return check_gpu(a.pos.empty() ? "" : a.pos[0]) ? 0 : 1;  // [MODEL]: what the graphics cards here are, whether they compute right, and how fast
    if (cmd == "machine") return vm::machine_command({args.begin() + 2, args.end()});  // the virtual PC as a child process: machine/pc.h
    if (cmd == "version") { std::printf("%s\n", update::version().c_str()); return 0; }
    const bool guided = cmd == "start"; if (guided || cmd == "serve") {  // --update off: no look for new versions, no keeper
        if (!a.opt.count("kept") && a.f("shared", 0) == 0 && a.s("update") != "off") if (const auto code = update::keep(args)) { if (guided) before_closing(); return *code; }
        update::begin(a.opt); limits::given(a.opt, guided);
    }
    if (guided) {  // the options of `serve`; without a model the page offers some
        std::printf("modelkaizo %s\n\n", update::version().c_str()); a.pos = {model_to_start(a.opt)}; if (a.pos[0].empty() && !a.opt.count("none")) { before_closing(); return 0; }
        a.opt["dir"] = chats_to_open(a.pos[0], a.opt); if (!places::inside(a.s("dir"))) std::printf("会話の場所    %s\n", a.s("dir").c_str());
    }
    if (cmd == "serve" || guided) {  // MODEL [--ram GB] [--spare on] [--ctx TOKENS] [--port N] [--dir FOLDER] [--data FOLDER] [--search off|URL] [--search-key-file FILE] [--vision FILE] [--update off] [--shared]: for people who come through a relay, none of whom is at home here
        if (a.s("dir").empty()) { a.opt["dir"] = places::chats(a.pos.at(0), true); std::printf("会話の場所: %s\n", a.s("dir").c_str()); }
        Door door(Door::profile(), a.f("shared", 0) == 0); Tunnel tunnel([] { std::error_code ec; return std::filesystem::exists(fs_path(Door::profile()) / "relay", ec) ? std::optional(relay_key()) : std::nullopt; });
        const bool none = guided && a.opt.count("none"); Options o = options(a); if (a.s("ctx").empty()) o.context = 0;  // as much as fits
        std::string sight = a.s("vision"), blind; const std::string at_model = none ? "" : models_here::sight(o.path); const bool beside = sight.empty() && !at_model.empty(); if (beside) sight = at_model;  // the encoder for pictures may lie next to the model. If it cannot be used, the chat starts without
        if (!sight.empty()) { o.besides = uint64_t(32) << 20; o.card_besides = uint64_t(352) << 20; }  // a picture and what the model gets to see of it; the encoder itself works where experts lie. On the card: enough for pictures of 2 megapixels
        std::unique_ptr<Model> mp; if (none) { mp = no_model(o); sight.clear(); o.card = kNoCard; } else { std::printf("モデルを読み込んでいます...\n"); std::fflush(stdout); card_opens(o); }
        if (!mp && o.card != kNoCard && guided && !limits::card_given()) try { mp = open_model(o); } catch (const std::exception& e) { limits::without_card(e.what()); o.card = kNoCard; o.card_memory = 0; }
        if (!mp) try { mp = open_model(o); } catch (const std::exception&) { if (!beside) throw; o.besides = 0; mp = open_model(o); blind = "メモリの上限が小さいため、画像を見られません。「設定」の「使う量の上限」で増やしてください。"; }
        Model& m = *mp; if (beside && blind.empty() && m.sees()) try { if (open_vision(sight, m.pool)->dim() != m.sees()) throw std::runtime_error("画像を読むファイルがこのモデルに合いません"); } catch (const std::exception& e) { blind = "画像を見るためのファイル(vision.gguf)を使えません。"; std::fprintf(stderr, "%s: %s\n", sight.c_str(), e.what()); }
        if (!blind.empty()) { sight.clear(); std::printf("%s\n", blind.c_str()); } eyes::opened(o.path, sight.empty() && !beside && m.sees() && m.tok.special("<|image_pad|>") >= 0, blind);
        if (guided && !none) { remember(o.path, named || places::inside(a.s("dir")) ? "" : a.s("dir")); places::used(Door::profile(), o.path); }
        std::thread([at = none ? places::models() : utf8(std::filesystem::absolute(fs_path(o.path)).parent_path())] { for (;;) { places::clean_models(at); places::clean_data(); std::this_thread::sleep_for(std::chrono::duration<double>(places::day())); } }).detach();  // only now, as whoever still chooses a model may go on with what is there
        std::string key; if (!a.s("search-key-file").empty()) { std::ifstream f(fs_path(a.s("search-key-file"))); if (!std::getline(f, key)) throw std::runtime_error("--search-key-file: cannot read a key"); while (!key.empty() && (key.back() == '\r' || key.back() == ' ')) key.pop_back(); }
        const std::string at = a.s("search", "on"); ChatEngine chat(m, a.s("dir"), at == "off" ? WebSearch("") : at == "on" ? WebSearch(WebSearch::kService, key) : WebSearch(at, key), a.s("vision").empty() && !m.sees() ? "" : sight);
        if (a.f("shared", 0) == 0) chat.pc = std::make_unique<Workshop>(places::data().folder + "/pc", [&m](uint64_t n) { m.lend_ram(n); });
        Monitor monitor(chat.activity(), Json::object({{"name", m.name}, {"capacity", m.opt.context}, {"kernels", m.K.name}, {"threads", m.pool.size()}}), double(m.opt.ram), a.s("dir"));
        const auto lies = [&](const char* n) { return std::filesystem::exists(fs_path(a.s("dir")) / n); };
        if (door.own() && (chat.plain() || lies(".rules") || lies(".files"))) { if (chat.plain()) std::printf("前からある会話を、あなただけが開ける形に変えています...\n"); std::fflush(stdout); if (const int n = chat.adopt(*door.own())) std::printf("前からある会話%d件を引き継ぎました。元の形に戻す方法は、docs/はじめかた.mdの「前の版の会話」にあります。\n", n); if (const int n = chat.plain()) std::printf("%d件は変えられませんでした。前の形のまま残してあります。\n", n); }
        if (door.own()) chat.open_notes(*door.own());
        if (const char* e = std::getenv("MK_SLOW")) m.on_layer = [t = std::atof(e)](double) { std::this_thread::sleep_for(std::chrono::duration<double>(t)); };  // for tests: as if the weights came from a slow SSD, until the first long text is read
        card_works(m); limits::opened(m, [&chat](int n) { chat.use_threads(n); }); chat.answered = limits::answered; chat.has_read = limits::has_read; chat.card_failed = limits::card_failed; if (guided) { models_here::opened(none ? "" : o.path, a.s("dir"), [&chat] { chat.leave_off(); }, [&chat] { return chat.idle(); }); if (!none) other_model::opened(o.path); chat.starts = other_model::asked; chat.ends = other_model::ended; } serve(chat, monitor, door, tunnel, (int)a.f(a.opt.count("at") ? "at" : "port", 8080), guided);
    }
    if (cmd == "link") { std::printf("e=%s\n", relay_address().c_str()); return 0; }  // the part of a link by which browsers know this PC through a relay
    if (cmd == "code") {  // [ADDRESS] [--port N]: whoever opens this link first gets the conversations from before there were secrets. ADDRESS: of a relay, or a whole link to it
        std::string at = a.pos.empty() ? "http://127.0.0.1:" + std::to_string((int)a.f("port", 8080)) : a.pos[0]; const bool has = at.find('#') != std::string::npos; if (!has) at = at.substr(0, at.find_last_not_of('/') + 1) + "/#";
        const std::string code = "code=" + Door::leave(Door::profile(), Door::Old), us = a.pos.empty() || at.find("e=" + relay_address()) != std::string::npos ? "" : "&e=" + relay_address();
        std::printf("前からある会話を引き継ぐブラウザで、次のリンクを開いてください。1時間以内に1回だけ使えます。人に見せないでください。\n%s%s%s%s\n", at.c_str(), has ? "&" : "", code.c_str(), us.c_str()); return 0;
    }
    if (cmd == "plain") {  // OUT_FOLDER [KEY] [--dir FOLDER]: all conversations of one person as they were before they were encrypted. KEY: what the page saves, the file or its text; without it, who runs this
        if (a.pos.empty()) throw std::runtime_error("usage: modelkaizo plain OUT_FOLDER [KEY_FILE] [--dir FOLDER]");
        Secret who; if (a.pos.size() > 1) { if (!saved_secret(a.pos[1], who)) throw std::runtime_error("指定されたファイルや文字に、会話の鍵がありません"); }
        else if (!std::filesystem::exists(fs_path(Door::profile()) / "secret")) throw std::runtime_error("このPCに会話の鍵がありません。画面の「鍵を保存」でできたファイルを、フォルダの後ろに書いてください");
        else who = *Door(Door::profile(), true).own();
        if (!named) { const auto o = places::settings(); const auto m = o.find("model"), d = o.find("dir"); a.opt["dir"] = d != o.end() ? d->second : places::chats(m == o.end() ? "" : m->second, true); }
        const auto r = ChatEngine::copy_plain(a.s("dir"), who, a.pos[0]); std::string left; for (auto& x : r.unread) left += (left.empty() ? "" : "、") + x;
        std::printf("会話%d件を暗号のない形で書き出しました: %s。%s%s\n", r.chats, a.pos[0].c_str(), left.empty() ? "読めなかったものはありません。" : "読めなかったもの: ", left.c_str()); return r.unread.empty() ? 0 : 1;
    }
    if (cmd == "eval") {  // MODEL --ids FILE [--gen N] [--logits OUT.bin] [--chunk N] [--kv FILES --save STATE | --load STATE]: raw token ids in, for checking against a reference
        double t = now_s(); auto mp = open_model(options(a)); Model& m = *mp;
        std::printf("loaded in %.1f s: kernels %s, %d threads, %d expert slots (%.2f GB), other weights %.2f GB%s\n", now_s() - t, m.K.name, m.pool.size(), m.ws->slots(), m.ws->cache_bytes() / 1e9, m.ws->resident_bytes() / 1e9, m.ws->streamed() ? (" with " + std::to_string(m.ws->streamed()) + " layers streamed, " + std::to_string(m.ws->streamed_bytes() / 1000000) + " MB on every pass").c_str() : m.ws->mapped() ? (", " + std::to_string(m.ws->mapped()) + " layers where the system keeps the file").c_str() : "");
        if (m.card) std::printf("on %s: %.1f MB, %d whole layers, %d of them come for their turn, places for %d experts%s\n", m.card->info().name.c_str(), m.ws->card_bytes() / 1e6, m.card_layers(), m.card_comes, m.card_experts, m.card_guesses() ? ", the guesser" : "");
        const auto ids = read_ids(a);
        auto s = m.new_state(a.s("kv"), Vault()); if (!a.s("load").empty()) m.load(*s, a.s("load"), Vault());  // continue a saved conversation, with the same --kv files
        const int V = m.vocab_out(), chunk = std::min((int)a.f("chunk", a.s("logits").empty() ? 2048 : kChunk), m.opt.max_batch), n = (int)ids.size(); FILE* out = a.s("logits").empty() ? nullptr : std::fopen(a.s("logits").c_str(), "wb");
        std::vector<float> lg(size_t(out ? chunk : 1) * V); t = now_s(); double cpu = cpu_seconds(); if (m.card) m.card->did = {}; int cur = 0;
        for (int i = 0; i < n; i += chunk) {
            const int k = std::min(chunk, n - i), want = out ? k : i + k == n; m.forward(*s, &ids[i], k, lg.data(), want);
            if (out) for (int j = 0; j < k; j++) std::fwrite(&lg[size_t(j) * V], 4, m.vocab, out);
            if (want) cur = argmax(&lg[size_t(want - 1) * V], m.vocab);
        }
        if (out) std::fclose(out);
        report(m, s.get(), "prompt", n, now_s() - t, cpu_seconds() - cpu); if (!a.s("save").empty()) m.save(*s, a.s("save"), Vault());
        const int gen = (int)a.f("gen", 0); if (!gen) return 0;
        std::printf("gen:"); t = now_s(); cpu = cpu_seconds(); std::vector<int> made{cur}; Sampling sp; sp.temperature = a.f("temp", 0); sp.presence = a.f("presence", 0); Decoder dec(m, sp, 1); dec.always = a.f("always", 0) != 0; dec.most = (int)a.f("most", dec.most); dec.echo = a.f("echo", 1) != 0; bool ended = false; m.accept(*s, (int)s->fresh.size());
        while ((int)made.size() < gen) cur = dec.step(*s, cur, [&](int k) { made.push_back(k); return true; }, ended);
        const double secs = now_s() - t; cpu = cpu_seconds() - cpu; const int count = (int)made.size() - 1; made.resize(gen); for (int k : made) std::printf(" %d", k);
        std::printf("\n"); if (dec.stats.echoed) std::printf("copied guesses: %lld, %lld right\n", (long long)dec.stats.echoed, (long long)dec.stats.echo_right);
        if (dec.stats.guessed) std::printf("guesses: %.2f tokens per step, %.0f%% of %lld right (%lld made), %.1f ms/token\n", double(dec.stats.tokens) / dec.stats.steps, 100.0 * dec.stats.accepted / std::max<int64_t>(1, dec.stats.guessed), (long long)dec.stats.guessed, (long long)dec.stats.tried, m.time.draft * 1000 / count); report(m, s.get(), "generation", count, secs, cpu); std::printf("%s\n", m.tok.decode(made).c_str()); return 0;
    }
    if (cmd == "selftest") {  // MODEL --ids FILE --dir DIR [--people 1]: undoing, resuming and dropping old blocks must not change what comes next
        Options o = options(a); o.context = 4096; auto mp = open_model(o); Model& m = *mp; auto ids = read_ids(a); const std::string dir = a.s("dir"); if (!named) throw std::runtime_error("--dir FOLDER is missing"); const int V = m.vocab_out(); std::vector<float> lg(size_t(kUndo) * V), ref(V); int fails = 0;
        auto greedy = [&](State& s, int n) { std::vector<int> r; for (int i = 0; i < n; i++) { r.push_back(argmax(lg.data(), m.vocab)); m.forward(s, &r.back(), 1, lg.data(), 1); } return r; };
        auto check = [&](const char* what, bool ok) { std::printf("%-58s %s\n", what, ok ? "ok" : "FAILED"); std::fflush(stdout); fails += !ok; };
        auto diff = [&] { double e = 0; for (int i = 0; i < m.vocab; i++) e = std::max(e, (double)std::fabs(lg[i] - ref[i])); return e; };
        const int n = std::min((int)ids.size(), (int)a.f("n", 301));
        auto s = m.new_state(dir + "/a", Vault()); m.forward(*s, ids.data(), n, lg.data(), 1); std::copy_n(lg.data(), V, ref.data()); m.save(*s, dir + "/a.state", Vault()); const auto want = greedy(*s, 12);
        { auto r = m.new_state(dir + "/a", Vault()); m.load(*r, dir + "/a.state", Vault()); std::copy_n(ref.data(), V, lg.data()); check("resume from disk", greedy(*r, 12) == want); }
        if (m.sees()) {
            const auto after = [&] { auto r = m.new_state(dir + "/a", Vault()); m.load(*r, dir + "/a.state", Vault()); std::vector<float> all; for (int t : want) { m.forward(*r, &t, 1, lg.data(), 1); all.insert(all.end(), lg.begin(), lg.begin() + m.vocab); } return all; };
            const auto before = after(); std::vector<float> seen(size_t(16) * m.sees()); for (size_t i = 0; i < seen.size(); i++) seen[i] = float(i * 7919 % 2001) / 1000 - 1;
            { auto p = m.new_state(); p->pictures.push_back({2, 4, 4, seen.data()}); m.forward(*p, ids.data(), std::min(n, 24), lg.data(), 1); }
            check("nor does another conversation's picture change that", after() == before);
        }
        { auto r = m.new_state(); for (int i = 0; i < n; i += 37) m.forward(*r, &ids[i], std::min(37, n - i), lg.data(), 1); const double e = diff(); std::printf("  largest logit change with a different batch size: %.2g\n", e); check("batch size does not matter", e == 0 && greedy(*r, 12) == want); }
        { auto r = m.new_state(); m.forward(*r, ids.data(), n, lg.data(), 1); std::vector<int> out; int next = argmax(lg.data(), m.vocab);  // right and wrong guesses mixed, as a draft model would produce
          for (int round = 0; (int)out.size() < 12; round++) { int t[9] = {next}; const int good = round % 4; for (int j = 1; j < 9; j++) t[j] = j <= good && out.size() + j < want.size() ? want[out.size() + j] : 100 + 7 * j + round;
            m.forward(*r, t, 9, lg.data(), 9); int k = 1; while (k < 9 && t[k] == argmax(&lg[size_t(k - 1) * V], m.vocab)) k++; m.accept(*r, k); out.insert(out.end(), t, t + k); next = argmax(&lg[size_t(k - 1) * V], m.vocab); }
          out.resize(12); check("rejected guesses leave no trace", out == want); }
        { auto r = m.new_state(); const int from = std::max(1, n - 20); m.forward(*r, ids.data(), from, lg.data(), 0);  // a question on the side before every token, taken back in full
          for (int i = from; i < n; i++) { m.forward(*r, ids.data(), 1 + i % kUndo, lg.data(), 1); m.accept(*r, 0); m.forward(*r, &ids[i], 1, lg.data(), 1); }
          check("tokens taken back leave no trace", diff() == 0 && greedy(*r, 12) == want); }
        { auto r = m.new_state(); const int part = n / 2; bool can = true; m.forward(*r, ids.data(), part, lg.data(), 0); m.accept(*r, part); m.forward(*r, ids.data(), std::min(n, m.opt.max_batch), lg.data(), 0);  // nor a long pass, for models that can do it
          try { m.accept(*r, 0); } catch (const std::exception&) { can = false; }
          if (can) { for (int i = part; i < n; i++) m.forward(*r, &ids[i], 1, lg.data(), 1); check("nor does a long pass that is taken back", diff() == 0 && greedy(*r, 12) == want); } }
        {   // questions asked along with a text, against the same ones asked one after the other, in short and long pieces; the context is small enough that old blocks are dropped on the way
            auto one = m.new_state(dir + "/c", Vault()), r = m.new_state(dir + "/a", Vault()); bool same = true; int together = 0; size_t at = 0; auto next = [&](int k) { std::vector<int> t; while (k--) t.push_back(ids[at++ % ids.size()]); return t; };
            const auto equal = [&](const float* x, const float* y) { same = same && !std::memcmp(x, y, size_t(m.vocab) * 4); };
            for (int k : {1, 3, 16, 30, 41, 255, 257, 600, 7, 1000, 900, 2, 1000, 5, 60}) {
                k = std::min(k, m.opt.max_batch - 3 * kUndo); const auto t = next(k); std::vector<std::vector<int>> asides{next(1 + k % kUndo), next(kUndo), next(1 + k % 5)}; std::vector<float> a(size_t(3) * V), b(size_t(3) * V);
                m.forward(*one, t.data(), k, lg.data(), 1); std::copy_n(lg.data(), V, ref.data()); m.accept(*one, k); for (size_t i = 0; i < 3; i++) { m.forward(*one, asides[i].data(), (int)asides[i].size(), &a[i * V], 1); m.accept(*one, 0); }
                if (m.forward_asking(*r, t.data(), k, lg.data(), asides, b.data())) together++; else { m.forward(*r, t.data(), k, lg.data(), 1); m.accept(*r, k); for (size_t i = 0; i < 3; i++) { m.forward(*r, asides[i].data(), (int)asides[i].size(), &b[i * V], 1); m.accept(*r, 0); } }
                equal(lg.data(), ref.data()); for (size_t i = 0; i < 3; i++) equal(&a[i * V], &b[i * V]);
                const auto more = next(kUndo); m.forward(*one, more.data(), kUndo, ref.data(), 1); m.forward(*r, more.data(), kUndo, lg.data(), 1); equal(lg.data(), ref.data()); m.accept(*one, k % kUndo); m.accept(*r, k % kUndo);
            }
            std::printf("  %d of 15 texts read together with their questions\n", together); check("asking along changes nothing", same && one->sound() && r->sound() && one->len() == r->len());
        }
        {   // passes of every length that keep any number of their tokens, saved and loaded at times, against one token at a time
            const int N = std::min(160, (int)ids.size()); auto one = m.new_state(dir + "/c", Vault()), r = m.new_state(dir + "/a", Vault()); std::vector<float> all(size_t(N) * V); for (int i = 0; i < N; i++) m.forward(*one, &ids[i], 1, &all[size_t(i) * V], 1);
            bool same = true;
            for (int round = 0, at = 0; at < N; round++) {
                const int k = 1 + round * 7 % kUndo, keep = std::min(N - at, 1 + round * 5 % k); int t[kUndo]; for (int j = 0; j < k; j++) t[j] = j < keep ? ids[at + j] : 100 + 7 * j + round;
                m.forward(*r, t, k, lg.data(), k); for (int j = 0; j < keep; j++) same = same && !std::memcmp(&lg[size_t(j) * V], &all[size_t(at + j) * V], size_t(m.vocab) * 4);
                m.accept(*r, keep); at += keep; if (round % 5 == 4) { m.save(*r, dir + "/c.state", Vault()); r.reset(); r = m.new_state(dir + "/a", Vault()); m.load(*r, dir + "/c.state", Vault()); }
            }
            check("nor does the length of a pass, wherever it ends", same);
        }
        { auto r = m.new_state(dir + "/b", Vault()); const int N = 5201; std::vector<int> big; while ((int)big.size() < N) big.insert(big.end(), ids.begin(), ids.end()); big.resize(N);
          for (int i = 0; i < N; i += 1024) m.forward(*r, &big[i], std::min(1024, N - i), lg.data(), 1);
          m.accept(*r, (int)r->fresh.size()); const bool ok = r->sound() && r->mem_len <= 4096 && r->len() == N;
          const auto x = greedy(*r, 8); std::printf("  after %lld tokens with room for 4096: %s\n", (long long)r->len(), m.tok.decode(x).c_str()); check("keeps going past the context limit", ok);
          { auto q = m.new_state(); std::vector<float> l(lg.size()); for (int i = 0; i < N; i += 1024) m.forward(*q, &big[i], std::min(1024, N - i), l.data(), 1); m.accept(*q, (int)q->fresh.size()); std::swap(l, lg); check("the same without a file", greedy(*q, 8) == x); std::swap(l, lg); }
          m.save(*r, dir + "/b.state", Vault()); std::copy_n(lg.data(), V, ref.data()); const auto y = greedy(*r, 8); auto q = m.new_state(dir + "/b", Vault()); m.load(*q, dir + "/b.state", Vault()); std::copy_n(ref.data(), V, lg.data()); check("resume after dropping blocks", greedy(*q, 8) == y); q.reset();
          int64_t least = 0; r->before_eviction = [&](int64_t k) { least = std::max(least, k); }; m.forward(*r, big.data(), 300, lg.data(), 1); m.save(*r, dir + "/c.state", Vault()); r.reset();
          q = m.new_state(dir + "/b", Vault()); m.load(*q, dir + "/b.state", Vault()); std::copy_n(ref.data(), V, lg.data()); check("resume from before more blocks were dropped", least <= N && greedy(*q, 8) == y); }
        if (m.ws->slots() && m.ws->guests() == 0 && s->disk()) {  // a small model: with the smallest cache it opens with, experts live in the attention memory of conversations until these need it
            Options q = o; q.kv_ram = 1 << 20; q.context = 1024; std::unique_ptr<Model> small; uint64_t no = 0, yes = m.ws->cache_bytes();
            while (yes - no > 4096) { q.cache = (no + yes) / 2; try { open_model(q); yes = q.cache; } catch (const std::exception&) { no = q.cache; } }
            q.cache = yes; small = open_model(q); auto run = [&](State& r, int from, int to) { for (int i = from; i < to; i += 24) small->forward(r, &ids[i], std::min(24, to - i), lg.data(), 1); };
            auto go_on = [&](State& r) { std::vector<int> y; for (int i = 0; i < 12; i++) { y.push_back(argmax(lg.data(), m.vocab)); small->forward(r, &y.back(), 1, lg.data(), 1); } return y; };
            const auto guests = [&](State& r) { small->save(r, dir + "/x.state", Vault()); return small->ws->guests(); };  // not those in the place of what is on a card
            auto x = small->new_state(dir + "/x", Vault()), y = small->new_state(dir + "/y", Vault()); const int most = small->ws->guests(), half = n / 2; run(*x, 0, half); run(*y, 0, n / 3); const int left = guests(*y); y.reset(); run(*x, half, n);
            std::printf("  %d experts in the memory of two conversations, then %d\n", most, left); check("lending attention memory leaves no trace", most > left && go_on(*x) == want);
            // The same with a long conversation, which needs the memory of the index too. Here nothing is lent, as all experts fit into the cache.
            q.context = 16384; q.kv_ram = o.kv_ram; small = open_model(q); q.cache = o.cache; auto large = open_model(q); auto z = large->new_state(dir + "/z", Vault()); const int part = n / 3 / 4 * 4; auto far = [&](Model& w, State& r) { w.stretch(r, 15000, 1); for (int i = part; i < n; i += 24) w.forward(r, &ids[i], std::min(24, n - i), lg.data(), 1); std::vector<int> y; for (int i = 0; i < 12; i++) { y.push_back(argmax(lg.data(), m.vocab)); w.forward(r, &y.back(), 1, lg.data(), 1); } return y; };
            large->forward(*z, ids.data(), part, lg.data(), 1); const auto wanted = far(*large, *z);
            x = small->new_state(dir + "/x", Vault()); const int before = small->ws->guests(); run(*x, 0, part); const int some = guests(*x); const auto got = far(*small, *x); const int after = guests(*x);
            std::printf("  %d experts in the memory of a long conversation, %d after the first tokens, then %d\n", before, some, after); check("lending the memory of the index leaves no trace", some > after && got == wanted);
            small.reset(); x.reset();  // in this order too
            q.context = 1024; q.cache = yes; q.besides = 1 << 20; small = open_model(q); small->look(false); x = small->new_state(dir + "/x", Vault()); int held[3];  // so does the RAM for pictures, and with a card what it has of the conversation itself, until that is saved
            run(*x, 0, half); held[0] = small->ws->guests(); small->look(true); held[1] = small->ws->guests(); held[2] = guests(*x); run(*x, half, n - 24); small->look(false); run(*x, n - 24, n);
            std::printf("  %d experts in the RAM for pictures, %d in that of what the card has\n", held[0] - held[1], held[1] - held[2]); check("lending the RAM for pictures leaves no trace", held[0] > held[1] && go_on(*x) == want);
            for (const bool helps : {true, false}) {  // the driver of a card takes more than was reckoned with: after an answer experts make room for that, once if it does not help
                q.cache = o.cache; q.besides = 0; small = open_model(q); x = small->new_state(dir + "/x", Vault()); run(*x, 0, half); int asked = 0; const uint64_t ram = small->opt.ram, block = small->ws->cache_bytes() / 8;
                const auto keep = [&] { small->keep_limit([&] { return ++asked > 2 && helps ? ram : ram + ram / 50 + block; }); }; keep(); const int first = asked; keep(); run(*x, half, n);
                check(helps ? "giving back what is over the limit leaves no trace" : "and is not tried again where it does not help", first == 3 && asked == (helps ? 4 : 3) && go_on(*x) == want);
            }
        }
        if (m.ws->slots()) {  // with as few places of our own as it opens with, experts are pushed out, asked for again and then computed where the system keeps the file
            Options q = o; q.spare = true; q.context = 256; q.kv_ram = 1; uint64_t no = 0, yes = m.ws->cache_bytes(); while (yes - no > 4096) { q.cache = (no + yes) / 2; try { open_model(q); yes = q.cache; } catch (const std::exception&) { no = q.cache; } }
            q.cache = yes; const auto d = open_model(q); std::vector<float> all[2]; int room = 0, there = 0;
            for (Model* w : {&m, d.get()}) { auto& got = all[w != &m]; auto x = w->new_state(); room = w->ws->slots() + w->ws->guests(); size_t at = 0; for (int k : {40, 1, 1, 7, 1, 25, 1, 40, 1, 1, 30, 1}) { std::vector<int> p; while ((int)p.size() < k) p.push_back(ids[at++ * 7 % ids.size()]); w->forward(*x, p.data(), k, lg.data(), 1); got.insert(got.end(), lg.begin(), lg.begin() + V); w->accept(*x, k); } }
            for (auto& e : m.ws->dir.experts) there += e.part[2].nc ? m.ws->experts() : 0;
            const auto used = d->ws->stats.lying; std::printf("  %llu experts used there, with room of our own for %d of %d\n", (unsigned long long)used, room, there); check("experts where the system keeps the file: the same numbers", all[0] == all[1]); check("experts where the system keeps the file: used there", used > 0 || !d->ws->lies_there() || room >= there);  // if all fit, none is asked for again
        }
        if (m.ws->slots() && !s->disk()) {  // the same for attention memory that lies in RAM as a whole, and on the card: as little room for experts as there can be, and conversations that grow past the end of theirs
            Options q = o; q.context = 2048; std::unique_ptr<Model> large, small; const auto least = [&](uint64_t& what, uint64_t yes, uint64_t step, auto&& good) { for (uint64_t no = 0; yes - no > step;) { what = (no + yes) / 2; bool ok = false; try { small.reset(); small = open_model(q); ok = good(); } catch (const std::exception&) {} (ok ? yes : no) = what; } what = yes; };
            const bool there = m.card && m.card_experts > 0;
            for (;; q.context *= 2) {  // until the attention memory of a layer has room for an expert at all
                q.cache = o.cache; small.reset(); large = open_model(q); least(q.cache, m.ws->cache_bytes(), 4096, [] { return true; }); small.reset(); small = open_model(q); auto x = small->new_state(dir + "/x", Vault()); if (small->ws->guests() || q.context >= 8192) break;
            }
            const int past = (int)q.context + 650;
            if (there) { least(q.card_memory, large->card->used(), 65536, [&] { return small->card_experts > 0; }); for (int i = 0; i < 16 && !(small && small->card_lent); i++) { q.card_memory += 65536; small.reset(); try { small = open_model(q); } catch (const std::exception&) {} } }
            small.reset(); small = open_model(q); std::vector<float> got; const auto run = [&](Model& w, State& r, int from, int to) { for (int i = from, k; i < to; i += k) {  // long passes compute experts on the processor, which has other bits than the card
                k = std::min(there && std::string(m.K.name) != "card" ? 13 : i % 5 ? 23 : 70, to - i); std::vector<int> t; for (int j = i; j < i + k; j++) t.push_back(ids[size_t(j) % ids.size()]); w.forward(r, t.data(), k, lg.data(), 1); got.insert(got.end(), lg.begin(), lg.begin() + m.vocab); } };
            const auto both = [&](Model& w) { got.clear(); auto x = w.new_state(dir + "/x", Vault()), y = w.new_state(dir + "/y", Vault()); const int first = w.ws->guests(); run(w, *x, 0, 200); const int some = w.ws->guests(); run(w, *x, 200, past); run(w, *y, 0, 100); run(w, *x, past, past + 100); run(w, *y, 100, 700); const int last = w.ws->guests(); return std::array<int, 3>{first, some, last}; };
            both(*large); const auto wanted = got; const auto held = both(*small); std::printf("  %d experts in the memory of two conversations, %d after the first tokens, then %d; on the card places for %d, and %d in it\n", held[0], held[1], held[2], small->card_experts, small->card_lent);
            check("lending attention memory leaves no trace", got == wanted && held[0] >= held[1] && held[0] > held[2] && (!there || small->card_lent > 0));
        }
        if (!m.ws->slots() && !s->disk() && m.opt.max_batch > 512) {  // where the room for long passes in the attention memory is missing to keep all weights in RAM, passes are shorter; nothing else changes
            Options q = o; q.card = kNoCard; q.draft = false; q.ram = usual_ram_bytes(); const auto opens = [&](uint64_t besides) { q.besides = besides; try { return open_model(q); } catch (const std::exception&) { return std::unique_ptr<Model>(); } };
            uint64_t yes = 0; for (uint64_t no = q.ram; no - yes > 1;) { const uint64_t x = yes + (no - yes) / 2; const auto a = opens(x); (a && !a->ws->streamed() ? yes : no) = x; }
            const auto a = opens(yes), b = opens(yes + 1), c = opens(0); std::printf("  passes of %d tokens with just enough RAM for all weights, of %d with all there is\n", a->opt.max_batch, c->opt.max_batch);
            check("shorter passes where they keep the weights in RAM", c->opt.max_batch == m.opt.max_batch && (a->opt.max_batch == 512 || a->state_bytes() == c->state_bytes()) && (!b || b->opt.max_batch == m.opt.max_batch));
            auto r = a->new_state(dir + "/a", Vault()); a->load(*r, dir + "/a.state", Vault()); std::vector<int> y{want[0]}; while (y.size() < want.size()) { a->forward(*r, &y.back(), 1, lg.data(), 1); a->accept(*r, 1); y.push_back(argmax(lg.data(), m.vocab)); } check("and a conversation goes on there", y == want);
            q.spare = true; std::unique_ptr<Model> d; for (int part : {16, 8, 4, 2}) if (auto x = opens(yes + a->ws->resident_bytes() / part); x && x->ws->mapped()) d = std::move(x);  // the system keeps the file in memory
            if (d) {
                std::printf("  %d layers computed from the memory in which the system keeps the file, passes of %d tokens\n", d->ws->mapped(), d->opt.max_batch);
                auto t = d->new_state(dir + "/a", Vault()); d->load(*t, dir + "/a.state", Vault()); std::vector<int> z{want[0]}; while (z.size() < want.size()) { d->forward(*t, &z.back(), 1, lg.data(), 1); d->accept(*t, 1); z.push_back(argmax(lg.data(), m.vocab)); }
                check("weights where the system keeps the file", z == want && !d->ws->streamed() && (d->opt.max_batch == 512 || d->state_bytes() == c->state_bytes()));
            } else if (a->ws->need().least < a->ws->need().whole) check("weights where the system keeps the file", false);  // else its layers are too small for that
        }
        if (!s->disk() && m.state_bytes() < 16 << 20) {  // of a small model: passes that are longer than what the attention memory holds
            Options q = o; q.context = 2048; q.draft = false; std::vector<int> t; while (t.size() < 1700) t.push_back(ids[(t.size() * 7 + t.size() / n) % n]); const auto w = open_model(q); std::vector<float> all[2];
            for (int part : {50, 2048}) { auto r = w->new_state(); for (int i = 0, k; i < 1700; i += k) { k = std::min({part, i < 1600 ? 1600 - i : 20, w->opt.max_batch}); w->forward(*r, &t[i], k, lg.data(), 1); w->accept(*r, k); if (i + k >= 1600) all[part == 50].insert(all[part == 50].end(), lg.begin(), lg.begin() + V); } }
            check("passes longer than the attention memory", all[0] == all[1]);
        }
        if (m.card && !m.ws->slots() && m.card_layers() > 3 && m.card_carries()) {  // a card with room for less than the model: the rest is computed here, comes to it for its turn, or does the one or the other
            const auto say = [&](Model& w) { std::vector<float> all; auto r = w.new_state(dir + "/x", Vault()); for (int i = 0, k; i < n; i += k) { k = std::min(i % 3 ? 70 : 9, n - i); w.forward(*r, &ids[i], k, lg.data(), 1); all.insert(all.end(), lg.begin(), lg.end()); w.accept(*r, k); }
                for (int i = 0; i < 12; i++) { const int t = argmax(lg.data(), m.vocab); w.forward(*r, &t, 1, lg.data(), 1); all.insert(all.end(), lg.begin(), lg.end()); w.accept(*r, 1); } return all; };
            Options q = o; q.context = 1024; q.draft = false; q.card_memory = 0; q.card_carries = 0; const auto wanted = say(*open_model(q)); const bool twin = std::string(m.K.name) == "card"; std::set<std::pair<int, int>> kinds; bool same = true;  // elsewhere the processor has other bits than the card
            for (int comes : {2, 4, 6}) for (uint64_t most = open_model(q)->card->used(), i = 0; i < 6; i++) { Options p = q; p.card_carries = comes; p.card_memory = most - most / 40 * i; try { auto w = open_model(p); if (!w->card_comes || !kinds.insert({w->card_layers(), w->card_comes}).second) continue; const auto got = say(*w); same = same && (got == wanted || !twin) && got == say(*w); } catch (const std::exception&) {} }
            for (auto [a, b] : kinds) std::printf("  %d layers on the card, %d of them come for their turn\n", a, b); check("layers that come to the card for their turn", same && !kinds.empty());
        }
        if (m.can_guess() && std::filesystem::exists(fs_path(o.path + ".guess"))) {  // the limit that nobody has set is not raised for guesses: with just enough room for the model it does without them
            Options q = o; q.card = kNoCard; q.ram = 0; q.draft = false; const uint64_t usual = usual_ram_bytes(); const auto open = [&](uint64_t besides, bool draft, uint64_t ram) { q.besides = besides; q.draft = draft; q.ram = ram; return open_model(q); };
            uint64_t yes = 0; for (uint64_t no = usual; no - yes > 1;) { const uint64_t x = yes + (no - yes) / 2; bool ok = false; try { ok = open(x, false, 0)->opt.ram == usual; } catch (const std::exception&) {} (ok ? yes : no) = x; }
            { auto a = open(yes, true, 0); check("the usual limit is not raised for guesses", a->opt.ram == usual && !a->can_guess()); }
            { auto a = open(yes, true, usual + usual / 10); check("a limit that somebody has set has room for them", a->opt.ram == usual + usual / 10 && a->can_guess()); }
            if (const uint64_t more = usual / 100; usual_ram_bytes(usual + more) >= usual + more) { auto a = open(yes + more, true, 0); check("it is raised for the model alone", a->opt.ram > usual && !a->can_guess()); }
        }
        if (m.card) {  // which then breaks: no wrong state may be written, whether a conversation is in a pass there or not
            const auto fails = [](auto f) { try { f(); return false; } catch (const std::exception&) { return true; } };
            for (const bool idle : {false, true}) {
                Options q = o; q.context = 1024; const auto w = open_model(q); auto r = w->new_state(dir + "/broken", Vault()); const std::string f = dir + "/broken.state"; std::error_code none; std::filesystem::remove(fs_path(f), none);
                w->forward(*r, ids.data(), 40, lg.data(), 1); w->accept(*r, 40); const auto next = [&] { Options c = q; c.card = kNoCard; const auto b = open_model(c); auto t = b->new_state(dir + "/broken", Vault()); b->load(*t, f, Vault()); b->forward(*t, &ids[40], 1, lg.data(), 1); return lg; };
                const bool here = w->keeps_all(!idle); std::vector<float> want; if (here) { w->save(*r, f, Vault()); want = next(); std::filesystem::remove(fs_path(f), none); }  // the card has only copies: what is written after it broke has to be right
                w->card->lose(); const bool told = idle || fails([&] { w->forward(*r, &ids[40], 1, lg.data(), 1); });
                if (here) { w->save(*r, f, Vault()); check(idle ? "after a card broke between passes the conversation is whole" : "nor does one that breaks in a pass take any of it", told && next() == want); continue; }
                const bool kept = fails([&] { w->save(*r, f, Vault()); }) && fails([&] { w->save(*r, f, Vault()); }) && !std::filesystem::exists(fs_path(f));
                check(idle ? "a card that breaks between passes leaves no wrong state" : "nor one that breaks in a pass", w->card_layers() || w->keeps_all(true) != w->keeps_all(false) ? told && kept && !w->card_error().empty() : told);
            }
            Options q = o; q.context = 1024; const auto w = open_model(q); if (!w->card_layers()) {
                auto r = w->new_state(); double last = 0; w->on_layer = [&](double done) { last = done; }; w->forward(*r, ids.data(), 1, lg.data(), 1); w->accept(*r, 1); w->on_layer = [&](double done) { if (done == last) w->card->lose(); };
                check("nor does one end that breaks in its last layer", fails([&] { w->forward(*r, &ids[1], 1, lg.data(), 1); }) && r->fresh.empty());
            }
        }
        { Options q = o; q.context = 1024; q.max_batch = 256; check_privacy(*open_model(q).release(), dir, ids, a.f("people", 0) != 0, check); }  // its threads stay until the end
        std::printf("peak RSS %.2f GB\n", peak_rss_bytes() / 1e9); return fails ? 1 : 0;
    }
    if (cmd == "bench" && a.pos.empty() && a.s("ids").empty()) { bench_pc(a.s("dir", "."), uint64_t(std::clamp(a.f("size", 4), 0.1, 4.0) * 1e9)); return 0; }  // [--dir FOLDER] [--size GB]: the same without a model, in about a minute
    if (cmd == "bench" && a.s("ids").empty()) { bench_computer(options(a)); return 0; }  // MODEL [--ram GB]: what limits the speed on this computer
    if (cmd == "bench") {  // MODEL --ids FILE --dir DIR [--sizes 8192,100000,...]: cost per token as the conversation grows
        Options o = options(a); if (a.s("ctx").empty()) o.context = 1048576;
        std::vector<int64_t> sizes; std::string z = a.s("sizes", "8192,100000,500000,1040000,1500000"); for (size_t p = 0; p < z.size();) { size_t e = z.find(',', p); if (e == std::string::npos) e = z.size(); sizes.push_back(std::atoll(z.substr(p, e - p).c_str())); p = e + 1; }
        auto mp = open_model(o); Model& m = *mp; bench_context(m, read_ids(a), named ? a.s("dir") : places::temp(), sizes, (int)a.f("gen", 48), a.f("keep", 0) != 0); return 0;
    }
    if (cmd == "verify") {  // MODEL: whether it is still as it was written, for example after copying it
        if (a.pos.empty()) throw std::runtime_error("usage: modelkaizo verify MODEL.mkp");
        std::printf(verify_pack(a.pos[0]) ? "%s is as it was written\n" : "%s is complete, but has no checksums: an earlier version wrote it\n", a.pos[0].c_str()); return 0;
    }
    if (cmd == "tokenize") {  // MODEL < text
        File f; f.open(a.pos.at(0), kOneWay); auto d = read_pack_dir(f); Tokenizer t; t.init(d);
        std::string in; char b[65536]; for (size_t n; (n = std::fread(b, 1, sizeof b, stdin)) > 0;) in.append(b, n);
        for (int i : t.encode(in)) std::printf("%d ", i);
        std::printf("\n"); return 0;
    }
    throw std::runtime_error("commands: start, check, pack, verify, serve, code, plain, version, eval, bench, selftest, tokenize");
} catch (const std::exception& e) {
    const bool guided = argc < 2 || std::string(argv[1]) == "start";
    if (dynamic_cast<const Stopped*>(&e)) std::printf("%s\n", e.what());
    else if (dynamic_cast<const std::bad_alloc*>(&e)) std::fprintf(stderr, "RAMが足りません。ほかのアプリを閉じて、もう一度試してください。\n");
    else std::fprintf(stderr, guided ? "\nうまくいきませんでした: %s\n" : "error: %s\n", e.what());
    if (guided) mk::models_here::failed(), before_closing();
    return 1;
}
