// Conversations that are computed now on the graphics card and now by the processor with only the matrices there, against the same without a
// card: every logit bit for bit. In random order: passes on the card, long texts and pictures read here, tokens taken back, two other
// conversations, new ones, and saved ones that go on with the other program. test_gpu_reading MODEL [SEED [STEPS [MB]]], with MK_ISA=card; MB: of the card. Without a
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
    Options o; o.path = argv[1]; o.ram = 1000000000; o.context = 4096; o.threads = 2; auto pc = open_model(o); o.card = 0; if (argc > 4) o.card_memory = uint64_t(std::atoi(argv[4])) * 1000000; auto both = open_model(o);
    auto* q = dynamic_cast<Qwen4*>(both.get()); if (!q || !q->card_layers()) { std::printf("no whole layers on the card\n"); return 1; }
    const int V = pc->vocab_out(), D = pc->sees(), seed = argc > 2 ? std::atoi(argv[2]) : 0, steps = argc > 3 ? std::atoi(argv[3]) : 40; std::vector<float> x(size_t(256) * V), y(x); int bad = 0, files = 0, did[8] = {};
    struct Talk { std::string a, b; std::unique_ptr<State> pc, both; int open = 0; };  // open: tokens not accepted yet
    auto fresh = [&] { Talk t; t.a = utf8(dir / std::to_string(files++)); t.b = utf8(dir / std::to_string(files++)); t.pc = pc->new_state(t.a, Vault()); t.both = both->new_state(t.b, Vault()); return t; };
    {
        std::mt19937 r(seed); Talk talk[3] = {fresh(), fresh(), fresh()}; std::string said;
        for (int i = 0; i < steps && !bad; i++) {
            const int who = r() % 4 ? 0 : 1 + int(r() % 2); Talk& t = talk[who]; const int what = i ? int(r() % 8) : 0; did[what]++; int n = 1 + int(r() % 16), back = 0; const bool here = what == 3 || what == 4; std::vector<float> seen;
            if (t.pc->len() > 3000 || what == 7) { t = fresh(); said += " new"; }
            if (here) n = 256 + int(r() % 80);
            if (what == 2) n = 17 + int(r() % 60);
            if (what == 5) { pc->accept(*t.pc, t.open); both->accept(*t.both, t.open); t.open = 0; const int64_t at = t.pc->len(); n = 24; seen.resize(size_t(16) * D); for (float& v : seen) v = float(int(r() % 2001) - 1000) / 1000; for (State* s : {t.pc.get(), t.both.get()}) s->pictures.push_back({at + 2, 4, 4, seen.data()}); }
            if (what == 6 && t.pc->len() && t.pc->pictures.empty()) {  // each goes on with what the other one has saved
                pc->save(*t.pc, t.a + ".state", Vault()); both->save(*t.both, t.b + ".state", Vault()); t.pc.reset(); t.both.reset(); std::swap(t.a, t.b); said += " saved";
                t.pc = pc->new_state(t.a, Vault()); pc->load(*t.pc, t.a + ".state", Vault()); t.both = both->new_state(t.b, Vault()); both->load(*t.both, t.b + ".state", Vault());
            }
            if (what < 2 && n > 1) back = int(r() % std::min(n, 8));
            std::vector<int> ids(n); for (int& v : ids) v = 7 + int(r() % 200);
            q->reading = {}; if (here) q->reading.way[0] = {1e9, Reading::kLong}, q->reading.way[1] = {1, Reading::kLong};
            const int k = std::min(n, 256); pc->forward(*t.pc, ids.data(), n, x.data(), k); both->forward(*t.both, ids.data(), n, y.data(), k); said += (who ? " " + std::to_string(who) + ":" : " ") + std::string(here ? "here " : what == 5 ? "picture " : "") + std::to_string(n);
            if (back) { pc->accept(*t.pc, n - back); both->accept(*t.both, n - back); said += "-" + std::to_string(back); }
            t.open = back ? 0 : n;
            if (std::memcmp(x.data(), y.data(), size_t(k) * V * 4)) { std::printf("OTHER logits after:%s\n", said.c_str()); bad++; }
        }
    }
    std::printf("seed %d: %d passes, %d on the card, %d longer, %d read here, %d with a picture, %d saved, %d new: %s\n", seed, steps, did[0] + did[1], did[2], did[3] + did[4], did[5], did[6], did[7], bad ? "FAILED" : "same bits"); return bad != 0;
}
