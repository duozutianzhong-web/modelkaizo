// What `selftest` does to find out whether conversations that go on side by side write, bit for bit, what each of them writes alone.
#include <cstring>

#include "decode.h"

namespace mk {

void check_streams(Model& m, const std::string& dir, const std::vector<int>& ids, const std::function<void(const char*, bool)>& check) {
    constexpr int kStreams = 8, kSteps = 26, kAlone = 12, kEnds = 10, kJoins = 6, kAll = kSteps + kAlone; const int V = m.vocab_out(); using States = std::vector<std::unique_ptr<State>>;
    struct Wanted { std::vector<int> in; std::vector<float> logits; std::string saved; }; std::vector<Wanted> want(kStreams);  // tokens put in, the logits after each, and the state after kSteps
    std::vector<float> lg(size_t(kStreams) * V); auto best = [&](const float* l) { return int(std::max_element(l, l + m.vocab) - l); }; auto same = [&](const float* l, int k, int i) { return !std::memcmp(l, &want[k].logits[size_t(i) * V], size_t(V) * 4); };
    auto read = [&](State& s, int from, int n, int by) { std::vector<int> t; for (int i = 0; i < n; i++) t.push_back(ids[size_t(from + int64_t(i) * by) % ids.size()]); for (int i = 0; i < n; i += 256) m.forward(s, &t[i], std::min(256, n - i), lg.data(), 1); m.accept(s, (int)s.fresh.size()); return best(lg.data()); };
    // Of a copy, as that knows nothing of places on disk.
    auto saved = [&](State& s) { const std::string f = dir + "/stream.state"; m.save(*m.copy(s), f, Vault()); return read_sealed(f, Vault()); };

    // Conversations of all lengths: within the first group, at the border of one, past what the attention looks at, and past what it holds.
    States all; int next[kStreams]; for (int k = 0; k < kStreams; k++) all.push_back(m.new_state(k == 6 ? dir + "/stream" : "", Vault()));
    next[0] = read(*all[0], 0, 301, 1); next[1] = read(*all[1], 3, 5, 1); next[2] = read(*all[2], 11, 150, 3); next[4] = read(*all[4], 7, 1100, 5); next[7] = read(*all[7], 20, 48, 1);
    read(*all[5], 2, 64, 1); m.stretch(*all[5], all[5]->capacity - 16, 1); next[5] = read(*all[5], 5, 7, 1);  // drops blocks while it goes on with the others
    read(*all[6], 9, 128, 1); m.stretch(*all[6], all[6]->capacity, 2); next[6] = read(*all[6], 1, 90, 1);  // has dropped some, and lies on disk
    { auto common = m.new_state(); read(*common, 30, 203, 1); all[3] = m.copy(*common); read(*common, 4, 9, 1); next[3] = read(*all[3], 40, 30, 1); }
    bool ok = true; for (int k = 0; k < kStreams; k++) {
        auto s = k == 3 ? m.new_state() : m.copy(*all[k]); if (k == 3) { read(*s, 30, 203, 1); ok = read(*s, 40, 30, 1) == next[3]; }
        auto& w = want[k]; w.in = {next[k]}; w.logits.resize(size_t(kAll) * V);
        for (int i = 0; i < kAll; i++) { if (i == kSteps) w.saved = saved(*s); m.forward(*s, &w.in[i], 1, &w.logits[size_t(i) * V], 1); w.in.push_back(best(&w.logits[size_t(i) * V])); }
    }
    check("a copy of a conversation goes on like it", ok);
    auto run = [&](States& s) {  // all at once, each with what it finds itself; then each alone, with guesses
        const int S = (int)s.size(); int at[kStreams], done[kStreams] = {}; std::copy_n(next, S, at); bool right = true;
        for (int t = 0; t < kSteps + kJoins; t++) {
            std::vector<State*> now; std::vector<int> in, who;
            for (int j = 0; j < S; j++) { const int k = t % 2 ? S - 1 - j : j; if (s[k] && t >= (k == 2 ? kJoins : 0) && done[k] < kSteps) { now.push_back(s[k].get()); in.push_back(at[k]); who.push_back(k); } }
            const int n = (int)now.size(); if (!n) break;
            if (t % 7 == 3) { m.forward(now.data(), std::vector<int>(n, ids[t]).data(), n, lg.data()); for (State* x : now) m.accept(*x, 0); }  // taken back
            m.forward(now.data(), in.data(), n, lg.data());
            for (int j = 0; j < n; j++) { const int k = who[j]; const float* l = &lg[size_t(j) * V]; right &= in[j] == want[k].in[done[k]] && same(l, k, done[k]); at[k] = best(l); if (++done[k] == kEnds && k == 1 && S > 2) s[k].reset(); }
        }
        for (int k = 0; k < S; k++) if (s[k]) {
            right &= saved(*s[k]) == want[k].saved; Sampling sp; sp.temperature = 0; Decoder d(m, sp, 1); d.always = true; std::vector<int> got; bool ended = false;
            while (!ended) at[k] = d.step(*s[k], at[k], [&](int x) { got.push_back(x); return (int)got.size() < kAlone - 1; }, ended);
            right &= std::equal(got.begin(), got.end(), &want[k].in[kSteps + 1]) && s[k]->sound(); m.forward(*s[k], &at[k], 1, lg.data(), 1); right &= same(lg.data(), k, kAll - 1);
        }
        check((std::to_string(S) + " side by side write what each writes alone").c_str(), right);
    };
    for (int S = 1; S <= 4; S++) { States s; for (int k = 0; k < S; k++) s.push_back(m.copy(*all[k])); run(s); }
    State* const twice[] = {all[0].get(), all[0].get()}; ok = false; try { m.forward(twice, next, 2, lg.data()); } catch (const std::exception&) { ok = true; } check("the same conversation twice is refused", ok);
    run(all);
}

}  // namespace mk
