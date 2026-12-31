// Conversations with one of the common transformers whose experts have not all a place on the graphics card, against the same without a card: every logit bit for bit. In random
// order: short passes there, long ones there layer by layer or here, tokens taken back, two other conversations, new ones, saved ones that go on with the other program, and
// passes that are broken off. At last the card breaks in the middle of a long text, and the conversation goes on without it. As much of the card is taken as leaves only a
// part of the experts there: first little, then half. test_gpu_long MODEL [SEED [STEPS]], with MK_ISA=card. Without a model or a driver there is nothing to test (77).
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <random>

#include "transformer.h"
using namespace mk;
namespace fs = std::filesystem;

int main(int argc, char** argv) {
    std::string why; if (argc < 2 || !Gpu::open(0, 0, why)) return 77;
    const fs::path dir = fs::temp_directory_path() / ("mk_gpu_long_" + std::to_string(std::random_device{}())); fs::create_directories(dir); struct Away { fs::path p; ~Away() { std::error_code e; fs::remove_all(p, e); } } away{dir};
    const int seed = argc > 2 ? std::atoi(argv[2]) : 0, steps = argc > 3 ? std::atoi(argv[3]) : 40; int bad = 0;
    Options o; o.path = argv[1]; o.ram = 1000000000; o.context = 1024; o.threads = 2; o.draft = false; auto pc = open_model(o); o.card = 0; auto both = open_model(o); const int all = both->card_experts; const uint64_t whole = both->card->used(); both.reset();
    const auto some = [&](int most) { for (uint64_t m = whole; m > 65536; m -= 65536) { o.card_memory = m; try { auto x = open_model(o); if (x->card_experts <= most) return x; } catch (const std::exception&) { break; } } return std::unique_ptr<Model>(); };
    for (const int part : {4, 2}) {
        both.reset(); both = some(all * (part - 1) / part); auto* q = dynamic_cast<Transformer*>(both.get()); if (!q || !q->card_reads()) { std::printf("no experts, or all of them, on the card\n"); return 1; }
        const int V = pc->vocab_out(); std::vector<float> x(size_t(256) * V), y(x); int files = 0, did[7] = {}, there = 0; std::mt19937 r(seed); std::string said;
        struct Talk { std::string a, b; std::unique_ptr<State> pc, both; };
        const auto fresh = [&] { Talk t; t.a = utf8(dir / std::to_string(files++)); t.b = utf8(dir / std::to_string(files++)); t.pc = pc->new_state(t.a, Vault()); t.both = both->new_state(t.b, Vault()); return t; };
        const auto tokens = [&](int n) { std::vector<int> ids(n); for (int& v : ids) v = 7 + int(r() % 200); return ids; };
        const auto saved = [&](Model& m, State& s, const std::string& f) { m.save(s, f + ".state", Vault()); };
        const auto loaded = [&](Model& m, const std::string& f) { auto s = m.new_state(f, Vault()); m.load(*s, f + ".state", Vault()); return s; };
        Talk talk[3] = {fresh(), fresh(), fresh()};
        for (int i = 0; i < steps && !bad; i++) {
            Talk& t = talk[r() % 4 ? 0 : 1 + r() % 2]; const int what = i ? int(r() % 7) : 2; did[what]++;
            if (what == 6 || t.pc->len() > 5000) { t = fresh(); said += " new"; }
            if (what == 5 && t.pc->len()) { saved(*pc, *t.pc, t.a); saved(*both, *t.both, t.b); t.pc.reset(); t.both.reset(); std::swap(t.a, t.b); t.pc = loaded(*pc, t.a); t.both = loaded(*both, t.b); said += " saved"; }
            if (what == 4) {
                said += " broken"; auto s = both->new_state(); const auto ids = tokens(40); both->on_layer = [&](double done) { if (done > 0.3) both->halt = true; };
                try { both->forward(*s, ids.data(), int(ids.size()), y.data(), 1); std::printf("a pass was not broken off\n"); bad++; } catch (const std::exception&) {}
                both->halt = false; both->on_layer = nullptr;
            }
            const bool lengthy = what == 1 || what == 2, here = what == 3; int n = here ? 256 : lengthy ? 17 + int(r() % (r() % 2 ? 60 : 640)) : 1 + int(r() % 16); n = std::min({n, pc->opt.max_batch, both->opt.max_batch});
            q->reading = {}; q->reading.warm = Reading::kWarm; if (here) q->reading.way[0] = {1e9, Reading::kLong}, q->reading.way[1] = {1, Reading::kLong};
            there += lengthy; const auto ids = tokens(n); const int k = std::min(n, 256);
            pc->forward(*t.pc, ids.data(), n, x.data(), k); both->forward(*t.both, ids.data(), n, y.data(), k); said += std::string(here ? " here " : " ") + std::to_string(&t - talk) + ":" + std::to_string(n);
            if (n >= Reading::kLong && (q->reading.way[1].tokens > (here ? Reading::kLong : 0)) != here) { std::printf("%d tokens were read %s\n", n, here ? "there" : "here"); bad++; }
            const int back = n > 1 && n <= 256 && r() % 2 ? int(r() % std::min(n, 17)) : 0; if (back || r() % 2) { pc->accept(*t.pc, n - back); both->accept(*t.both, n - back); said += "-" + std::to_string(back); }
            if (std::memcmp(x.data(), y.data(), size_t(k) * V * 4)) { std::printf("OTHER logits after:%s\n", said.c_str()); bad++; }
        }
        Talk& t = talk[0]; const auto& moved = both->card_experts; std::printf("seed %d, places for %d of %d experts: %d short passes, %d long ones there, %d here, %d broken off, %d saved, %d new: %s\n", seed, moved, all, did[0], there, did[3], did[4], did[5], did[6], bad ? "DIFFERENT" : "same bits");
        // The card breaks: the pass says so, what is written afterwards is as it was before the pass, and the processor goes on from there.
        pc->accept(*t.pc, int(t.pc->fresh.size())); both->accept(*t.both, int(t.both->fresh.size())); saved(*both, *t.both, t.b); const auto ids = tokens(300); bool said_so = false; q->reading = {};
        both->on_layer = [&](double done) { if (done > 0.4) both->lose_card("the graphics card failed: run (-4)"); };
        try { both->forward(*t.both, ids.data(), int(ids.size()), y.data(), 1); } catch (const std::exception&) { said_so = true; }
        t.both.reset(); auto on = loaded(*pc, t.b); pc->forward(*on, ids.data(), int(ids.size()), y.data(), 1); pc->forward(*t.pc, ids.data(), int(ids.size()), x.data(), 1); const bool same = said_so && !std::memcmp(x.data(), y.data(), size_t(V) * 4);
        std::printf("the card breaks in the middle of a text: %s\n", same ? "same bits without it" : said_so ? "DIFFERENT" : "nobody noticed"); bad += !same; for (auto& e : talk) e = {};
    }
    return bad != 0;
}
