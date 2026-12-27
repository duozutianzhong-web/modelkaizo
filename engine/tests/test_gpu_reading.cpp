// A conversation that is computed now on the graphics card and now by the processor with only the matrices there, against one without a card:
// every logit bit for bit. test_gpu_reading MODEL, with MK_ISA=card; without a model or a driver there is nothing to test (77).
#include <cstdio>
#include <cstring>

#include "qwen4.h"
using namespace mk;

int main(int argc, char** argv) {
    std::string why; if (argc < 2 || !Gpu::open(0, 0, why)) return 77;
    Options o; o.path = argv[1]; o.ram = 1000000000; o.context = 4096; o.threads = 2; auto pc = open_model(o); o.card = 0; auto both = open_model(o);
    auto* q = dynamic_cast<Qwen4*>(both.get()); if (!q || !q->card_layers()) { std::printf("no whole layers on the card\n"); return 1; }
    const int V = pc->vocab_out(); std::vector<float> x(size_t(256) * V), y(x); int bad = 0, passes = 0;
    for (const std::vector<int>& turns : {std::vector<int>{16, -256, 16, 1, -300, -300, 5, 16}, {-512, 16, -256, 3, 300, -700, 16}, {300, -256, -256, 40, 1, 1, -1000, 1, 16}}) {  // below 0: read by the processor
        auto a = pc->new_state(), b = both->new_state(); int at = 0;
        for (int t : turns) {
            const int n = std::abs(t), k = std::min(n, 256); std::vector<int> ids(n); for (int& i : ids) { i = 7 + (at * 37 + at * (at / 5)) % 200; at++; }
            q->reading = {}; if (t < 0) q->reading.way[0] = {1e9, Reading::kLong}, q->reading.way[1] = {1, Reading::kLong};
            pc->forward(*a, ids.data(), n, x.data(), k); both->forward(*b, ids.data(), n, y.data(), k); passes++;
            if (std::memcmp(x.data(), y.data(), size_t(k) * V * 4)) { std::printf("%d tokens %s, up to %d: OTHER logits\n", n, t < 0 ? "here" : "on the card", at); bad++; }
        }
    }
    std::printf("%d passes: %s\n", passes, bad ? "FAILED" : "same bits"); return bad != 0;
}
