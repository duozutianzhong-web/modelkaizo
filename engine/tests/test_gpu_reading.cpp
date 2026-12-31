// Conversations that are computed now on the graphics card and now by the processor with only the matrices there, against the same without a
// card: every logit bit for bit. In random order: passes on the card, long texts there, as a whole or in slices, long texts and pictures read here, tokens taken back, two other
// conversations, new ones, and saved ones that go on with the other program. Between a pass and accept(), and after it: guesses of the look-ahead
// layer for either, a short conversation on the side, a pass that is broken off, and others at work on the card. Old blocks are dropped. test_gpu_reading MODEL [SEED [STEPS [MB [CONTEXT [BESIDES]]]]], with MK_ISA=card; MB: of the card. With CONTEXT
// that has to be so small that its attention memory holds experts. BESIDES: MB for others at work there, too. With 0 steps: one
// conversation that a single text takes from a tenth of CONTEXT to nearly all of it, short ones before and after it, and a card that breaks while experts make room. Without a
// model or a driver there is nothing to test (77).
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <random>

#include "qwen4.h"
using namespace mk;
namespace fs = std::filesystem;

int main(int argc, char** argv) {
    std::string why; if (argc < 2 || !Gpu::open(0, 0, why)) return 77;
    const fs::path dir = fs::temp_directory_path() / ("mk_gpu_reading_" + std::to_string(std::random_device{}())); fs::create_directories(dir); struct Away { fs::path p; ~Away() { std::error_code e; fs::remove_all(p, e); } } away{dir};
    Options o; o.path = argv[1]; o.ram = 1000000000; o.context = argc > 5 ? std::atoi(argv[5]) : 1024; o.threads = 2; auto pc = open_model(o); o.card = 0; if (argc > 4) o.card_memory = uint64_t(std::atoi(argv[4])) * 1000000; o.card_besides = argc > 6 ? uint64_t(std::atoi(argv[6])) * 1000000 : 0; auto both = open_model(o);
    auto* q = dynamic_cast<Qwen4*>(both.get()); if (!q || !q->card_layers()) { std::printf("no whole layers on the card\n"); return 1; }
    const int V = pc->vocab_out(), D = pc->sees(), seed = argc > 2 ? std::atoi(argv[2]) : 0, steps = argc > 3 ? std::atoi(argv[3]) : 40; std::vector<float> x(size_t(256) * V), y(x); int bad = 0, files = 0, did[8] = {}, between[5] = {}, dropped = 0, layers = 0; const int lent = both->card_lent, places = both->card_experts + lent; if (argc > 5 && !lent) { std::printf("the attention memory lends nothing\n"); return 1; }
    struct Talk { std::string a, b; std::unique_ptr<State> pc, both; int open = 0; };  // open: tokens not accepted yet
    auto fresh = [&] { Talk t; t.a = utf8(dir / std::to_string(files++)); t.b = utf8(dir / std::to_string(files++)); t.pc = pc->new_state(t.a, Vault()); t.both = both->new_state(t.b, Vault()); return t; };
    if (!steps) {
        std::mt19937 r(seed); const auto same = [&](const char* what, bool ok) { std::printf("%s %s, %d places open\n", ok ? "ok  " : "FAIL", what, q->open_on_card()); bad += !ok; };
        std::vector<int> ids; const auto say = [&](Talk& t, int n) {  // in passes as long as the card takes them
            bool ok = true; for (int k; n && ok; n -= k) {
                k = std::min(n, n > 16 && q->reads_on_card() ? q->reads_on_card() : 16); ids.resize(k); for (int& v : ids) v = 7 + int(r() % 200); const int e = std::min(k, 16); layers += k > 16;
                pc->forward(*t.pc, ids.data(), k, x.data(), e); both->forward(*t.both, ids.data(), k, y.data(), e); pc->accept(*t.pc, int(t.pc->fresh.size())); both->accept(*t.both, int(t.both->fresh.size())); ok = !std::memcmp(x.data(), y.data(), size_t(e) * V * 4);
            }
            return ok;
        };
        const int all = both->card_experts + lent, first = int(o.context) / 11; Talk a = fresh(), b = fresh(), c = fresh(); same("a short one", say(b, 40)); const int some = q->open_on_card();
        same("a longer one", say(a, first)); const int before = q->open_on_card(); same("a long text in one go", say(a, first * 10 - 100)); const int after = q->open_on_card(); same("the answer to it", say(a, 40)); same("the short one goes on", say(b, 40));
        same("a new one", say(c, 40)); same("its experts have the places again", q->open_on_card() == some && some > before && before > after && after >= both->card_experts && some <= all);
        // It breaks: the first thing that is asked of it after the places have closed fails. The processor goes on with what was there before.
        bool ok = say(c, 460); int open; int64_t at; do { open = q->open_on_card(); at = c.pc->len(); ok = ok && say(c, 16); } while (ok && q->open_on_card() == open && at < 2000);
        c = fresh(); same("as far as where places close", say(c, int(at) - 16)); both->save(*c.both, c.b + ".state", Vault()); same("the next tokens need the places", say(c, 16) && ok && q->open_on_card() == open); const std::vector<int> latest = ids; both->card->lose(); bool told = false;
        try { both->forward(*c.both, ids.data(), 16, y.data(), 16); } catch (const GpuError&) { told = true; } same("it breaks while places close", told && q->open_on_card() < open);
        const int each = q->reads_on_card(); a.both.reset(); b.both.reset(); c.both.reset(); o.card = kNoCard; o.card_memory = o.card_besides = 0; both.reset(); both = open_model(o); c.both = both->new_state(c.b, Vault()); both->load(*c.both, c.b + ".state", Vault());
        ids = latest; for (int i = 0; i < 3; i++) { if (i) { pc->forward(*c.pc, ids.data(), 16, x.data(), 16); pc->accept(*c.pc, 16); } both->forward(*c.both, ids.data(), 16, y.data(), 16); both->accept(*c.both, 16); bad += std::memcmp(x.data(), y.data(), size_t(16) * V * 4) != 0; }
        std::printf("%d passes layer by layer, %d at a time; the processor goes on after the card broke: %s\n", layers, each, bad ? "FAILED" : "same bits"); return bad != 0;
    }
    {
        std::mt19937 r(seed); Talk talk[3] = {fresh(), fresh(), fresh()}; std::string said;
        const auto meanwhile = [&](Talk& t) {  // none of it may change what the conversations say
            const int what = int(r() % 5); between[what]++; const auto token = [&] { return 7 + int(r() % 200); };
            if (what < 2) { Talk& g = what ? t : talk[&t == talk]; if (g.open || !g.both->len()) return; Guess to; int x = token(); said += what ? " guess" : " other-guess"; for (int i = 0, n = 1 + int(r() % 9); i < n && both->guess(*g.both, i, x, to); i++) x = to.top[0].second; }
            if (what == 2) {
                said += " brief"; Model::Brief a(*pc), b(*both); std::vector<int> ids(1 + r() % 16); for (int& v : ids) v = token();
                for (int k = 0; k < 2; k++) { pc->forward(*a, ids.data(), int(ids.size()), x.data(), 1); both->forward(*b, ids.data(), int(ids.size()), y.data(), 1); if (std::memcmp(x.data(), y.data(), size_t(V) * 4)) { std::printf("OTHER logits on the side after:%s\n", said.c_str()); bad++; } }
            }
            if (what == 3) {
                said += " broken"; auto s = both->new_state(); std::vector<int> ids(40, token()); both->on_layer = [&](double done) { if (done > 0.3) both->halt = true; };
                try { both->forward(*s, ids.data(), int(ids.size()), y.data(), 1); std::printf("a pass was not broken off\n"); bad++; } catch (const std::exception&) {}
                both->halt = false; both->on_layer = nullptr;
            }
            if (what == 4) try { said += " aside"; Gpu& g = *both->card; const size_t n = 1 << 20; Gpu::Aside a(g, n, n, n, {n}); std::memset(g.there(), 0x5a, n); g.begin(); g.up(0, n); g.then(); g.down(0, n); g.run(); } catch (const GpuError&) {}  // no room for that
        };
        for (int i = 0; i < steps && !bad; i++) {
            const int who = r() % 4 ? 0 : 1 + int(r() % 2); Talk& t = talk[who]; const int what = i ? int(r() % 8) : 0; did[what]++; int n = 1 + int(r() % 16), back = 0; const bool here = what == 3 || what == 4; std::vector<float> seen;
            if (t.pc->len() > 5000 || what == 7) { t = fresh(); said += " new"; }
            if (here) n = 256;
            if (what == 2) { n = 17 + int(r() % (r() % 2 ? 60 : 640)); n = std::min({n, pc->opt.max_batch, both->opt.max_batch}); layers += q->reads_on_card() >= n; }
            if (what == 5) { pc->accept(*t.pc, int(t.pc->fresh.size())); both->accept(*t.both, int(t.both->fresh.size())); t.open = 0; const int64_t at = t.pc->len(); n = 24; seen.resize(size_t(16) * D); for (float& v : seen) v = float(int(r() % 2001) - 1000) / 1000; for (State* s : {t.pc.get(), t.both.get()}) s->pictures.push_back({at + 2, 4, 4, seen.data()}); }
            if (what == 6 && t.pc->len() && t.pc->pictures.empty()) {  // each goes on with what the other one has saved
                pc->save(*t.pc, t.a + ".state", Vault()); both->save(*t.both, t.b + ".state", Vault()); t.pc.reset(); t.both.reset(); std::swap(t.a, t.b); said += " saved";
                t.pc = pc->new_state(t.a, Vault()); pc->load(*t.pc, t.a + ".state", Vault()); t.both = both->new_state(t.b, Vault()); both->load(*t.both, t.b + ".state", Vault());
            }
            if ((what < 2 && n > 1) || (what == 2 && n <= 256)) back = int(r() % std::min(n, what == 2 ? 17 : 8));
            std::vector<int> ids(n); for (int& v : ids) v = 7 + int(r() % 200);
            q->reading = {}; if (here) q->reading.way[0] = {1e9, Reading::kLong}, q->reading.way[1] = {1, Reading::kLong};
            const int k = std::min(n, 256); pc->forward(*t.pc, ids.data(), n, x.data(), k);
            both->forward(*t.both, ids.data(), n, y.data(), k); said += (who ? " " + std::to_string(who) + ":" : " ") + std::string(here ? "here " : what == 5 ? "picture " : "") + std::to_string(n);
            dropped += t.both->mem_len < t.both->len();
            t.open = n; if (r() % 2) meanwhile(t);
            if (back) { pc->accept(*t.pc, n - back); both->accept(*t.both, n - back); said += "-" + std::to_string(back); }
            if (back) t.open = 0;
            else if (r() % 2) { pc->accept(*t.pc, int(t.pc->fresh.size())); both->accept(*t.both, int(t.both->fresh.size())); t.open = 0; }
            if (r() % 2) meanwhile(t);
            if (std::memcmp(x.data(), y.data(), size_t(k) * V * 4)) { std::printf("OTHER logits after:%s\n", said.c_str()); bad++; }
        }
    }
    std::printf("seed %d: %d passes, %d on the card, %d longer, %d of them layer by layer, %d read here, %d with a picture, %d saved, %d new; between: %d guesses, %d on the side, %d broken off, %d at work beside; %d with blocks dropped; %d of %d places in the attention memory: %s\n", seed, steps, did[0] + did[1], did[2], layers, did[3] + did[4], did[5], did[6], did[7], between[0] + between[1], between[2], between[3], between[4], dropped, lent, places, bad ? "FAILED" : "same bits"); return bad != 0;
}
