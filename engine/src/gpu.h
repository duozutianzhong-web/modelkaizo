// Matrix products on a graphics card, through whatever Vulkan driver the PC has. Without one, open() says why and the engine computes as
// before. The results are those of the scalar kernels, bit for bit. Not thread-safe: one thread talks to the card.
#pragma once
#include <memory>
#include <string>
#include <vector>

#include "gpu/vk.h"
#include "platform.h"
#include "qmat.h"

namespace mk {

struct GpuError : std::runtime_error { using std::runtime_error::runtime_error; };

class Gpu {
public:
    struct Info { std::string name; int kind = 0; uint64_t memory = 0, free = 0; bool dot = false; };  // kind: 1 part of the processor, 2 a card of its own, 4 a program that acts as one
    static constexpr int kAtOnce = 8;  // vectors in one reading of the weights

    static std::vector<Info> list(std::string& why);
    // The card with the number `which` in list(), -1: the best real one. `limit`: bytes of its memory to use at most, 0: 80% of what is free. `plain`: without the
    // fast integer instructions, to test what older cards run.
    static std::unique_ptr<Gpu> open(int which, uint64_t limit, std::string& why, bool plain = false);
    ~Gpu();
    const Info& info() const { return info_; }
    uint64_t left() const { return limit_ - std::min(limit_, used_ + spare_); }
    void spare(uint64_t bytes) { spare_ = bytes; }  // that much is for conversations, and not for matrices
    static bool takes(Fmt f) { return f == Fmt::K5 || f == Fmt::K6 || f == Fmt::B8 || f == Fmt::N4 || f == Fmt::X3 || f == Fmt::D3 || f == Fmt::Y3 || floats(f); }
    static bool floats(Fmt f) { return f == Fmt::BF || f == Fmt::FF; }  // takes vectors as they are

    int put(const QMat& m);  // copies the weights over and returns the number for product(); throws GpuError if there is no room
    // A place for weights that change, and product() with a matrix that starts `offset` bytes into it; m: its layout. feed() copies `from` right away; the
    // next begin() puts it there, so that whatever follows finds it. Up to kFeeds times between two lists.
    static constexpr int kFeeds = 8;
    int reserve(uint64_t bytes);
    bool full() const { return fed_ == kFeeds; }
    void feed(int place, const uint8_t* from, uint64_t bytes);
    struct Swap { int place; uint8_t* ram; uint64_t bytes; };
    void swap(const std::vector<Swap>& all);  // the contents of both, right away; at most kFeeds, and not while a feed() waits
    void product(int place, uint64_t offset, const QMat& m, size_t from, size_t step_in, int n, size_t to, size_t step_out);
    void expect(uint64_t bytes) { expected_ = bytes; }  // that much will be put, so that no more memory is taken than that
    // Room for vectors, on the card and for the way there and back. Offsets are in bytes and multiples of 4.
    void work(size_t bytes);
    uint8_t* there() { return static_cast<uint8_t*>(up_.host); }           // written here, then sent with up()
    const uint8_t* back() const { return static_cast<const uint8_t*>(down_.host); }  // to be read here after run()
    void vectors(const std::vector<float>& all);  // what the steps read besides matrices; once, before the first step
    // Memory on the card that keeps its contents, for a conversation; full of zeros.
    int room(uint64_t bytes);
    void leave(int room);
    void up_to(int room, size_t from, size_t to, size_t bytes);  // from there(); as steps
    void down_from(int room, size_t from, size_t to, size_t bytes);
    // One list of steps, then run(). Steps may overlap unless a then() stands between them.
    void begin();
    void up(size_t at, size_t bytes);
    // Of the groups [first, end) of a matrix with n vectors, which are as put_input() leaves them and step_in apart. The first result is
    // that of the first row of `first`.
    void product(int matrix, size_t from, size_t step_in, int n, size_t to, size_t step_out, int first, int end);
    // A step of gpu/layer.comp on x * y work groups; `state`: from room(), or -1 if it needs none.
    enum Step : uint32_t { TAKE, LOW, GATE, BYTES, CONVOLVE, KEEP, LENGTHS, DELTA, FOLD, ACT, SHARE, NUMBERS };
    void step(Step s, const std::vector<uint32_t>& places, int state, uint32_t x, uint32_t y = 1);
    void then();
    void down(size_t at, size_t bytes);
    void run() { go(); finish(); }
    void go();      // the same in two halves: other work can be done meanwhile
    void finish();
    static size_t input_bytes(Fmt f, int nc) { return floats(f) ? size_t(nc) * 4 : size_t(nc) + nc / 32 * 4 + nc / 16 * 4; }
    static void put_input(Fmt f, int nc, const QInput& in, uint8_t* to);

private:
    // Parts: a matrix may be larger than what the card can look at at once.
    struct Matrix { struct Part { int arena; uint32_t at; int groups; }; std::vector<Part> part; Fmt fmt{}; int nc = 0; uint32_t lut = 0; };
    struct Room { vk::Handle buffer = 0, memory = 0; void* host = nullptr; uint64_t bytes = 0; };
    struct Arena { Room room; uint64_t used = 0; vk::Handle set = 0; };
    struct Push { uint32_t at, stride, extra, scales, mins, d, dmin, rows, nc, from, step_in, to, step_out; };
    Gpu() = default;
    void start(uint64_t limit);
    Room take(uint64_t bytes, vk::Flags usage, vk::Flags must, vk::Flags should);
    void drop(Room& r);
    void wipe(const Room& r);
    void send(const Room& to, uint64_t at, const uint8_t* from, uint64_t bytes);
    vk::Handle program(uint32_t id, vk::Handle shader, uint32_t a, uint32_t b, uint32_t c);
    void product(const Matrix& m, size_t from, size_t step_in, int n, size_t to, size_t step_out, int first, int end);
    Arena& arena(uint64_t least, uint64_t wanted);
    void bind_sets();
    void barrier(vk::Flags from_stage, vk::Flags to_stage, vk::Flags from, vk::Flags to);
    void feeds();
    void check(int32_t r, const char* what) const;

    std::shared_ptr<void> library_; vk::Functions f_; vk::Instance instance_ = nullptr; vk::Physical card_ = nullptr; vk::Device device_ = nullptr; vk::Queue queue_ = nullptr;
    vk::Properties properties_{}; vk::Memory memory_{}; uint32_t family_ = 0;
    vk::Handle pool_ = 0, set_layout_ = 0, state_layout_ = 0, layout_ = 0, shader_ = 0, steps_ = 0, state_sets_ = 0, sets_ = 0, fence_ = 0; vk::Commands commands_ = nullptr;
    static constexpr int kStates = 256;  // conversations at a time
    struct Kept { Room room; vk::Handle set = 0; }; std::vector<Kept> kept_; int vectors_ = -1;
    std::vector<std::pair<uint32_t, vk::Handle>> programs_; std::vector<Arena> arenas_; std::vector<Matrix> matrices_; uint64_t expected_ = 0;
    struct Place { int arena; uint64_t at, bytes; }; std::vector<Place> places_; Room feed_; uint64_t feed_step_ = 0; int fed_ = 0; struct Feed { int place; uint64_t bytes; } feeds_[kFeeds];
    Room up_, down_, work_; Info info_; uint64_t spare_ = 0, limit_ = 0, used_ = 0, range_ = 0; bool open_ = false, sent_ = false;
};

}  // namespace mk
