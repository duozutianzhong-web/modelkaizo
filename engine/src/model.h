// What every model has in common: weights under a RAM budget, matrix products on all threads, mixtures of experts, and
// the interface that chat, decoding and tests use.
#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <climits>
#include <cmath>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "crew.h"
#include "gpu.h"
#include "kernels.h"
#include "kv_store.h"
#include "threadpool.h"
#include "tokenizer.h"
#include "weight_store.h"

namespace mk {

constexpr int kNoCard = -2, kAnyCard = -1;
struct Options {
    std::string path;
    std::shared_ptr<const PackDir> hollow;  // instead of the path: see WeightStore
    bool draft = true;     // use the model's own look-ahead layer to guess tokens; never changes what is written
    uint64_t ram = 0;      // total budget in bytes; 0 = decide from the machine
    uint64_t besides = 0;  // so much of it stays free for what the program does besides the model
    int threads = 0;       // 0 = physical cores, or fewer while they are not worth it; see crew.h
    bool spare = false;    // the system may keep the file of the weights in memory that nobody uses, which is not counted in `ram`
    int io_threads = 8;    // reads at once where the system cannot do them without threads
    int max_batch = 2048;    // tokens whose experts are loaded together
    uint64_t cache = ~uint64_t(0);  // at most so much of it for experts; for tests
    int card = kNoCard;        // number of the graphics card to use, kAnyCard: the best one with memory of its own
    uint64_t card_besides = 0;  // so much of its memory is for what the program computes there besides the model; experts lie there only in between
    int card_carries = -1;     // so many of the layers that it has no room for come to it for their turn in every pass, an even number; -1: as many as make a pass shorter
    uint64_t card_memory = 0;  // at most so much of its memory; 0 = 80% of what is free there
    int64_t context = 32768; // tokens the attention memory holds, reserved up front; 0 = as many as the model and the budget allow
    uint64_t kv_ram = uint64_t(100) << 20;  // for attention memory; the rest is read from SSD when a token looks at it, which is little
};

constexpr int kUndo = 16;    // tokens of the latest forward() that can still be rejected
static_assert(kUndo <= kGroup, "linear attention keeps its state at the last two group borders only, enough to step back by one group");
constexpr int kChunk = 256;  // tokens computed together inside a layer

// What a model remembers about one conversation. All of it is allocated up front.
struct State {
    std::vector<int> tokens;  // accepted tokens
    std::vector<int> fresh;   // from the latest forward(), not yet accepted
    std::vector<int> older_notes;  // what the older form of saved states has besides: see ChatEngine::convert()
    int64_t capacity = 0, mem_len = 0;      // attention memory, in tokens; the conversation itself may be longer
    std::function<void(int64_t)> before_eviction;  // called before files are written that states saved with fewer tokens than this refer to
    struct Picture { int64_t first; int cols, rows; const float* v; };  // stands for cols * rows tokens of the conversation, from `first` on, which are read as these vectors instead; v: only needed until they have been
    std::vector<Picture> pictures;          // in order; the owner adds one before its first token is read
    bool met = false;                       // its subject is no news to the expert cache
    int64_t len() const { return (int64_t)tokens.size(); }
    virtual ~State() = default;
    virtual int64_t room() const { return capacity - mem_len; }  // tokens until something must be dropped
    virtual std::vector<char> forgotten() const { return std::vector<char>(size_t(len() - mem_len) / 4, 1); }  // by 4 tokens of the conversation: no longer in the attention memory
    virtual int64_t choices() const { return 0; }  // blocks dropped by use, not by age: which ones depends on the passes, so reading again may drop others
    virtual KvStore::Stats* disk() { return nullptr; }
    virtual bool sound() const { return true; }                  // internal consistency, for tests
};

bool better(const std::pair<float, int>& a, const std::pair<float, int>& b);  // the higher logit, of two alike the lower number
struct Guess { std::vector<std::pair<float, int>> top; double p = 0; };  // likeliest tokens with their logits, best first; p: probability of the best
struct Timing { double draft = 0, attn = 0, index = 0, linear = 0, moe = 0, mix = 0, ple = 0, head = 0, embed = 0, load = 0, io_wait = 0; };

class Model {
public:
    virtual ~Model() = default;
    virtual std::unique_ptr<State> new_state(const std::string& kv_path, const Vault& v) = 0;  // kv_path: a prefix for the files of its attention memory, which only v opens
    std::unique_ptr<State> new_state() { return new_state("", Vault()); }  // leaves nothing on disk
    // A short second conversation beside the one that is open, for a question that is not to see it. It lies in RAM that experts leave to it
    // for as long as it is there. Only one at a time, and at most kBrief / 4 tokens in one pass; of more than kBrief in all the oldest are lost.
    static constexpr int kBrief = 4096;
    struct Brief { Model& m; std::unique_ptr<State> s; explicit Brief(Model& m); ~Brief() { s.reset(); m.ws->take_back(); } State& operator*() { return *s; } };
    virtual std::vector<Memory> memory_files(uint64_t form = 0) const = 0;  // what new_state() adds to the prefix; form: that of an older conversation, the number its saved states begin with
    virtual uint64_t state_bytes() const = 0;  // RAM of one conversation
    // Runs n tokens after the accepted ones. logits receives the last n_logits rows (vocab_out() wide).
    virtual void forward(State& s, const int* tokens, int n, float* logits, int n_logits) = 0;
    // The same for n tokens that stay, with their last logits, and in one go for what is only asked behind them: `answers` receives the last logits of
    // each of the asides, as if forward() had read it alone after the n tokens and accept(0) had undone it. False if this cannot be done here; then nothing has happened.
    virtual bool forward_asking(State&, const int* /*tokens*/, int /*n*/, float* /*logits*/, const std::vector<std::vector<int>>& /*asides*/, float* /*answers*/) { return false; }
    // Keeps the first n tokens of the latest forward(); the rest are undone.
    virtual void accept(State& s, int n) = 0;
    virtual void save(State& s, const std::string& file, const Vault& v) = 0;
    virtual void load(State& s, const std::string& file, const Vault& v) = 0;  // s: fresh from new_state() with the same files
    virtual bool can_guess() const { return false; }
    static constexpr size_t kCardWork = size_t(32) << 20;  // for the vectors on the graphics card
    virtual bool card_carries() const { return false; }  // whether layers can come to it for their turn: all of their weights, and nothing else reads them
    WeightStore::Paces paces();  // measured in a few tenths of a second; all 0 if the card cannot fetch and compute at the same time, or not with the same bits as one after the other: that is tried here
    virtual std::vector<uint64_t> card_beside() const { return {}; }  // what layers need there besides their matrices: WeightStore::load()
    virtual uint64_t card_work() const { return 0; }  // how much more than kCardWork the room for vectors on the graphics card takes
    virtual bool keeps_all(bool /*in_pass*/) const { return false; }  // whether a conversation is still whole when the card breaks, between passes or in one
    virtual int card_layers() const { return 0; }  // layers that run on the graphics card as a whole
    virtual bool card_guesses() const { return false; }  // the small model that guesses runs there, too
    virtual int sees() const { return 0; }  // length of the vectors it can read in place of the tokens of a picture; 0: none
    // Guesses what follows `token`, the i-th token after the accepted ones (0 = known, later ones = earlier guesses).
    virtual bool guess(State&, int /*i*/, int /*token*/, Guess&) { return false; }
    virtual void stretch(State&, int64_t /*len*/, uint64_t /*seed*/) { throw std::runtime_error("not available for this model"); }  // test aid, see bench.cpp
    WeightStore::Need need() const { const auto n = ws->need(); return {n.least + besides_, n.whole + besides_}; }  // the same for the whole budget with the present context
    int vocab_out() const { return head_.nr; }
    void look(bool on);  // true before a picture is looked at, false once what the model gets to see of it is gone: until then the RAM for that holds experts
    void lend_ram(uint64_t bytes);  // to another program that takes so much and counts for our limit; 0: it has ended. See WeightStore::make_room()
    // Between answers: if we hold more than our limit all the same, as the driver of a card can take more than was reckoned with, the experts get so much less
    // for good. Where that does not help, it is said once and not tried again. held: what we hold.
    void keep_limit(const std::function<uint64_t()>& held = held_bytes);
    void set_threads(int most, bool fewer) { pool.resize(most); crew_ = Crew(pool.most()); fewer_ = fewer; }  // fewer: while writing, whenever not all are worth it
    void check(const float* logits) const;  // throws Spoiled unless all are numbers
    void best(const float* logits, int n, int most, std::vector<std::pair<float, int>>& top) const;  // the highest, best first
    void notice(int token) { if (size_t(token) / kRows < heat_.size()) heat_[token / kRows] = ++heat_clock_; }  // it is likely in this conversation

    int vocab = 0;
    std::string name;
    Tokenizer tok;
    std::unique_ptr<Gpu> card;  // null without one
    int card_experts = 0;       // so many experts have a place there; 0: they are computed here
    int card_comes = 0;         // layers that come there for their turn, see Options::card_carries
    int card_lent = 0;          // and so many more as long as the conversation does not need the room
    const std::string& card_error() const { return card_error_; }  // the card is lost; nothing can be computed any more
    void lose_card(const std::string& why) { card_error_ = why; if (card) card->lose(); if (card_comes) Gpu::alone(why); }  // from now on every pass says so
    std::shared_ptr<WeightStore> ws;
    ThreadPool pool;
    Timing time;
    const Kernels& K;
    Options opt;
    std::function<void(double)> on_layer;  // told before each layer how much of the pass is done, 0 to 1
    std::atomic<bool> halt{false};  // another thread needs the model: the pass under way ends before its next layer by throwing, and its state is of no use any more
    bool shortened = false;  // opt.context, as more would take too much of the RAM allowed; nobody had said how long it is to be
    bool writes = false;  // the logits asked for are for choosing the next word: exact for all that can be chosen, rough for the rest

protected:
    explicit Model(const Options& o);
    struct MoeRule { int dim, experts, top_k, ff; bool sigmoid = false, normalize = true; float scale = 1, clamp = 0; bool gelu = false, shifted = false; float situ = 0, situ_up = 0; bool square = false; int router_dim = 0; };  // clamp: limit of the expert activations, 0 = none; shifted: the second factor counts from -1; situ: the activation is bounded smoothly, the factors by these; square: experts without a gate, relu(x)^2; router_dim: length of what the router reads, if not dim
    struct Limits { float gate = 0, up = 0; };  // of the two factors in a feed-forward part, before the activation; up = 0: none
    struct MoeLayer { Limits limits, shared_limits; QMat router; const float* bias = nullptr; bool shared = true; QMat sg, su, sd; const float *sgate = nullptr, *factor = nullptr, *tilt = nullptr, *gb = nullptr, *ub = nullptr, *db = nullptr; };  // factor: of each expert's output; tilt: added to the router's output; the last three: biases, one row for each expert
    enum { S_Q, S_QMOE, S_ROUTER, S_EXP, S_QEXP, S_SG, S_SU, S_SD, S_GUESS, S_QHEADS, S_SPREAD, S_SPREAD_Y, S_SPREAD_INJ, S_FIRST };  // scratch buffers; models number theirs from S_FIRST
    float* scratch(int id, size_t floats);
    // Around a pass of n tokens: a long one takes its large buffers from the expert cache, so that no RAM has to wait for it unused,
    // and a short one as many threads as are worth it.
    struct Work { Model& m; Work(Model& model, int n); ~Work(); int n_; double t0_, wait_, cpu_; };
    void quantize_all(const float* x, size_t xs, int n, int nc, int id, int pad = 0, bool here = false);  // to qin_; the last `pad` inputs are zeros that x does not have; here: on this thread alone
    // Quantised inputs as steps of a region: places() says where they will be, fill() computes [from, end) of one, a multiple of 32 apart.
    struct Inputs { const float* x; size_t stride; int nc, pad; std::vector<QInput> at; };
    Inputs places(const float* x, size_t xs, int n, int nc, int pad, int id);
    Inputs places(const QMat& m, const float* x, size_t xs, int n, int id);  // only x where m takes floats
    void fill(const Inputs& in, int t, int from, int end) const;
    static int slices(const Inputs& in) { return in.at.empty() || !in.at[0].q ? 0 : (in.nc - in.pad + 511) / 512; }  // per input, for fill_slices()
    void fill_slices(const Inputs& in, int a, int e) const { for (const int p = slices(in), all = in.nc - in.pad; a < e; a++) fill(in, a / p, a % p * 512, std::min(all, (a % p + 1) * 512)); }
    auto filling(const Inputs& in) const { const int n = slices(in) * (int)in.at.size(); return pool.step(n, n, [this, &in](int a, int e) { fill_slices(in, a, e); }); }
    // Products of the same inputs with several matrices, as one step.
    struct Product { const QMat* m; float* out; size_t stride; int first = 0, end = INT_MAX; const Inputs* in = nullptr; int last() const { return std::min(end, m->groups()); } };  // of the groups [first, end); in: other inputs
    template <class... P> auto products(const Inputs& in, const P&... p) const {
        const std::array<Product, sizeof...(P)> all{p...}; int g = 0; bool any = false; for (auto& o : all) if (o.m->card < 0) g += o.last() - o.first; else any = true;
        return pool.step(g + any, std::max(1, g / (pool.size() * 4)), [this, &in, all, any](int a, int e) {
            if (any) {  // the first item is all that the card does
                if (!a) { std::vector<CardJob> jobs; for (auto& o : all) if (o.m->card >= 0) { const auto& i = o.in ? *o.in : in; jobs.push_back({o.m, i.at.data(), o.out + size_t(o.first) * kRows, o.stride, o.first, o.last()}); } on_card(jobs, (int)in.at.size()); }
                a--; e--;
            }
            for (auto& o : all) {
                if (o.m->card >= 0) continue;
                const int G = o.last() - o.first, from = o.first + std::max(a, 0), to = o.first + std::min(e, G); const auto& i = o.in ? *o.in : in;
                if (from < to) K.matmul(*o.m, i.at.data(), (int)i.at.size(), o.out + size_t(from) * kRows, o.stride, from, to);
                a -= G; e -= G;
            }
        });
    }
    // Products of n inputs each with matrices on the graphics card, one thread at a time. Never throws: see card_sound().
    struct CardJob { const QMat* m; const QInput* in; float* out; size_t stride; int first, end; };  // of the groups [first, end); out: for the first of them
    void on_card(const std::vector<CardJob>& jobs, int n) const;
    void card_sound() const { ws->sound(); if (!card_error_.empty()) throw std::runtime_error(card_error_); }
    void inputs(const QMat& m, const float* x, size_t xs, int n, bool here = false);  // to qin_, as m needs them
    void mm(const QMat& m, const float* x, size_t xs, int n, float* out, size_t os);
    void words(const float* x, int n, float* out);  // the output head
    void mm_ready(const QMat& m, const QInput* in, int n, float* out, size_t os);
    // Every head has its own block of rows in m: out[t][h] = m_h * x[t][h].
    void mm_heads(const QMat& m, int heads, const float* x, size_t xs, size_t xh, int n, float* out, size_t os, size_t oh);
    // router_x: what the choice is made from, if not from x.
    void moe(const MoeRule& r, const MoeLayer& L, int il, const float* x, int n, float* y, const float* router_x = nullptr);
    // Reading experts early: before the attention of a layer, expect() takes an estimate of what moe() will choose from. Worth it if foresee(): layers that seldom miss one are faster without.
    // Of a long pass as many tokens as a chunk has are enough if they come from all over it: spread() copies m of the n rows of x.
    bool foresee(int il, int n) const;
    float* spread(int id, float* x, size_t width, int n, int m);
    // What it returns asks for them; other threads can go on meanwhile. x: of m tokens, n: all of the pass.
    std::function<void()> expect(const MoeRule& r, const MoeLayer& L, int il, const float* x, int m, int n);
    using Rows = std::function<void(const std::vector<std::pair<int, int>>& groups, float* to)>;
    void quick_head(const float* x, int most, Guess& g, const Rows& rows = {}, const QMat* head = nullptr);  // rows: gives the logits of these groups, in full, instead of the product with x; among the tokens noticed lately and the most common ones
    // Loads the weights into what the budget leaves after one conversation and `work` bytes of work space. batch: what the longest
    // pass takes on top of it.
    void open_card();  // if one is wanted
    void open_weights(uint64_t work, uint64_t batch, int layers);
    int layers_in_all = 1; int full_batch_ = opt.max_batch; static constexpr int kShortBatch = 512;  // what was wished for: opt.max_batch is less if that keeps all weights in RAM
    void meet(State& s) { card_sound(); if (!s.met) ws->new_subject(); s.met = true; }  // at the start of every pass
    void enter(int layer) { card_sound(); if (halt) throw std::runtime_error("halted"); if (on_layer) on_layer(double(layer) / std::max(layers_in_all, 1)); const double t = now_s(); ws->use(layer); const double w = now_s() - t; time.load += w; time.io_wait += w; }  // before computing a layer of the main pass

    QMat head_;
    std::vector<QInput> qin_;

private:
    mutable GpuShare card_share_{3e9};  // products
    mutable std::string card_error_;
    uint64_t for_pictures() const; Idle eyes_;  // the RAM for pictures
    std::mutex limit_; uint64_t over_ = 0, lent_ = 0; bool beside_ = false, tried_ = false;  // what the cache gives up for keep_limit() and for lend_ram(), whether that other program runs, whether nothing helps
    uint64_t besides_ = 0;  // RAM for other things than weights
    static constexpr int kExact = 256;  // words that get their exact logit where text is written
    static constexpr int kHot = 4096;  // groups of 16 tokens that guesses choose from
    static constexpr int kFew = kUndo;  // guesses take no more
    struct Scratch { Buffer own; uint8_t* p = nullptr; size_t n = 0; };  // p, n: the memory in use, own or borrowed
    std::vector<Scratch> scr_; bool borrow_ = false; Crew crew_; bool fewer_;
    std::vector<int64_t> heat_; int64_t heat_clock_ = 0;  // when each group was last noticed
    std::vector<std::pair<int, int>> hot_; int hot_age_ = 0;  // ranges of groups
};

std::unique_ptr<Model> open_model(const Options& o);
std::unique_ptr<Model> no_model(Options o);  // for a chat without one: it knows no token (vocab is 0), and nothing can be asked of it
uint16_t quantize8(const float* f, int len, int8_t* out);  // to 8 bits with one scale, which is returned as a half float
inline void touch(Buffer& b) { for (size_t i = 0; i < b.n; i += kPage) ((volatile uint8_t*)b.p)[i] = 0; }  // takes the memory now, not as the conversation grows
inline float sigmoid(float x) { return 1.0f / (1.0f + std::exp(-x)); }
void bench_computer(const Options& o);
void bench_context(Model& m, const std::vector<int>& ids, const std::string& dir, const std::vector<int64_t>& sizes, int gen, bool keep = false);

}  // namespace mk
