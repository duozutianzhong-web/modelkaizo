// Matrix products on a graphics card, through whatever Vulkan driver the PC has. Without one, open() says why and the engine computes as
// before. The results are those of the scalar kernels, bit for bit. Not thread-safe: one thread talks to the card.
#pragma once
#include <algorithm>
#include <atomic>
#include <climits>
#include <functional>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "gpu/vk.h"
#include "platform.h"
#include "qmat.h"

namespace mk {

struct GpuError : std::runtime_error { using std::runtime_error::runtime_error; };

// How much work goes into one list. Meanwhile the screen may stand still, and after two seconds Windows takes the driver for dead. So it begins
// with little and follows what the lists have taken: on a fast card everything soon goes at once.
struct GpuShare {
    double most, seconds = 0.1;  // most: in whatever the work is counted; seconds: that a list may take
    void ran(double work, double took) { if (work > 0) most = std::min(8 * most, work * seconds / std::max(took, 1e-6)); }
};

class Gpu {
public:
    struct Info { std::string name; int kind = 0; uint64_t memory = 0, free = 0; bool dot = false; };  // kind: 1 part of the processor, 2 a card of its own, 4 a program that acts as one
    struct Block { int arena; uint32_t at; };  // a place of one's own among the matrices, in words of 32 bits
    static constexpr int kAtOnce = 16;  // vectors in one reading of the weights

    static std::vector<Info> list(std::string& why);
    // The card with the number `which` in list(), -1: the best real one. `limit`: bytes of its memory to use at most, 0: 80% of what is free. `plain`: without the
    // fast integer instructions and without fetching from the RAM of others, to test what older cards run. direct: may try that, and goes on without if it fails.
    static std::unique_ptr<Gpu> open(int which, uint64_t limit, std::string& why, bool plain = false, bool direct = true);
    static std::unique_ptr<Gpu> plan();  // not a card, but adds up in used() what one would have to hold; no list may be made with it
    ~Gpu();
    const Info& info() const { return info_; }
    uint64_t left() const { return limit_ - used_; }
    uint64_t used() const { return used_; }
    uint64_t ram() const { return ram_; }  // of the PC, for the way there and back
    uint64_t range() const { return range_; }  // bytes of a room that programs can look at
    static bool takes(Fmt f) { return f == Fmt::K5 || f == Fmt::K4 || f == Fmt::K6 || f == Fmt::B8 || f == Fmt::Q4 || f == Fmt::M4 || coded(f) || floats(f); }
    static bool coded(Fmt f) { return f == Fmt::N4 || f == Fmt::X2 || f == Fmt::S4 || f == Fmt::K2 || f == Fmt::D3 || f == Fmt::Y3 || f == Fmt::X1 || f == Fmt::K3 || f == Fmt::Y2; }  // those of coded.comp
    static bool floats(Fmt f) { return f == Fmt::BF || f == Fmt::FF; }  // takes vectors as they are

    // What it has done since it was opened. card_s: it computed, by its own clock, 0 if it has none; lists_s: from handing a list over to its end.
    struct Work {
        double passes = 0, lists = 0, stops = 0, ram = 0, disk = 0, back = 0, card_s = 0, lists_s = 0, ssd_s = 0, back_s = 0;  // ram, disk: where experts came from; ssd_s: waiting for those; back: experts that went from the card to RAM; back_s: of lists_s, what that took at most while nothing else was waited for
        Work operator-(const Work& w) const { return {passes - w.passes, lists - w.lists, stops - w.stops, ram - w.ram, disk - w.disk, back - w.back, card_s - w.card_s, lists_s - w.lists_s, ssd_s - w.ssd_s, back_s - w.back_s}; }
        std::string line(double seconds) const;  // seconds: of all of it, the engine's part included. Empty without a pass
    } did;
    int put(const QMat& m);  // copies the weights over, unless they are there, and returns the number for product(); throws GpuError if there is no room
    void expect(uint64_t bytes) { expected_ = bytes; }  // that much will be put, so that no more memory is taken than that
    Block room(size_t bytes, bool zeros = true);  // for what stays from list to list, such as states. Throws as put()
    uint64_t widest() const { return range_; }  // the most that room() can give at once
    void write(Block b, const void* from, size_t bytes);  // these two not while a list is being made
    void read(Block b, void* to, size_t bytes);
    // Other programs: they see an arena as buffer 0 and the room for vectors as buffer 1, both of words, and up to 128 bytes of push constants.
    int shader(const uint32_t* words, size_t bytes);
    // Room for vectors, on the card and for the way there and back. Offsets are in bytes and multiples of 4.
    void work(size_t bytes);
    double took() const { return took_; }  // seconds, the latest list
    void lose() { lost_ = true; }  // it has failed: run() throws from now on
    int works() const { return works_; }  // goes up when nothing of what was in the room is left: work() made it anew, or somebody wrote over it
    void overwrite() { works_++; }        // for who writes there without a care for what others keep
    // Another room for vectors until this ends, for work of another kind; the first one keeps what it holds. `there`, `back`: bytes for the way. It lies where lends() says: that gives
    // so many bytes, if it can, and gets them back when it is asked for none.
    std::function<std::optional<Block>(uint64_t bytes)> lends;
    class Aside {
    public:
        Aside(Gpu& g, size_t bytes, size_t there, size_t back, const std::vector<size_t>& more = {});  // more: bytes of places of its own, as room() makes them. Throws as put()
        ~Aside();
        Aside(const Aside&) = delete;
        Aside& operator=(const Aside&) = delete;
        Block more(int i) const { return {first_ + i, 0}; }
    private:
        Gpu& g_; struct Kept; std::unique_ptr<Kept> kept_; int first_ = 0;
        void end();
    };
    uint8_t* there() { return static_cast<uint8_t*>(up_.host); }           // written here, then sent with up()
    const uint8_t* back() const { return static_cast<const uint8_t*>(down_.host); }  // to be read here after run()
    // One list of steps, then run(). Steps may overlap unless a then() stands between them.
    void begin(bool stops = false);  // stops: the products do nothing once word 0 of the room for vectors is not 0. See gpu_run.h
    void up(size_t at, size_t bytes) { up(at, bytes, at); }
    void up(size_t at, size_t bytes, size_t from);  // from there() + from
    // Of the groups [first, end) of a matrix with n vectors, which are as put_input() leaves them and step_in apart. The first result is
    // that of the first row of `first`.
    void product(int matrix, size_t from, size_t step_in, int n, size_t to, size_t step_out, int first = 0, int end = INT_MAX);
    void step(int shader, std::initializer_list<uint32_t> constants, int arena, const void* push, size_t bytes, uint32_t x, uint32_t y = 1, uint32_t z = 1);  // x, y, z: work groups
    void up_to(Block b, size_t from, size_t bytes);  // from there() + from into a place of one's own, and from one to back() + to
    void down_from(Block b, size_t to, size_t bytes);
    void move(Block b, size_t at, size_t bytes, bool out);  // between the room for vectors, from byte `at` on, and a place of one's own; out: into that
    // One more room for the way there, whose size work() leaves alone, for what is large and may be written before a list is begun.
    uint8_t* stage(size_t bytes);
    void up_stage(Block b, size_t from, size_t bytes);
    void down_stage(Block b, size_t to, size_t bytes);  // the other way, to be read there after run()
    bool reads_stage() const { return stage_.cached; }  // else the processor would read it far too slowly
    // The card fetches straight out of this memory of the PC, if the driver lets it: what it has fetched from stays locked in RAM until unsee() or the end. Not while a list is being made.
    void see(uint8_t* p, uint64_t bytes);  // nullptr: none any more
    bool sees(const uint8_t* p, size_t bytes);  // whether it can; false: through stage()
    void unsee(const uint8_t* p, size_t bytes);  // before the system gets it back; sees() may lock it again
    bool proves(Block b, const uint8_t* p, size_t bytes);  // fetches it and compares what came. If that is something else, false, and it sees nothing any more
    void up_from(Block b, const uint8_t* p, size_t bytes);  // which it sees, and which nobody may change until run() is over
    bool returns() const { return returns_ && foreign_ && !refused_; }  // whether it can also write there
    void down_into(Block b, uint8_t* p, size_t bytes);  // which it sees, and which nobody may touch until run() is over
    // Weights that lie in what it sees and come only for their turn. fetch() starts at once, beside lists that compute, if the card has a queue for that; the next list after await() begins when all has come.
    struct Piece { const uint8_t* from; Block to; size_t bytes; };
    static constexpr int kWays = 2;  // so many fetches at a time
    bool apart() const { return aside_ != queue_ && !alone_; }
    static void alone(const std::string& why);  // something went wrong while one queue copied and the other computed: no card does that any more until the program ends
    void fetch(int way, const std::vector<Piece>& pieces);
    void await(int way) { awaited_.push_back(way); }
    int lend(const QMat& m, Block at);  // a matrix as put() makes it, whose weights somebody else brings to that place
    void then();
    void down(size_t at, size_t bytes) { down(at, bytes, at); }
    void down(size_t at, size_t bytes, size_t to);  // to back() + to
    void run();
    static size_t input_bytes(Fmt f, int nc) { return floats(f) ? size_t(nc) * 4 : size_t(nc) + nc / 32 * 4 + nc / 16 * 4; }
    static void put_input(Fmt f, int nc, const QInput& in, uint8_t* to);

private:
    // Parts: a matrix may be larger than what the card can look at at once.
    struct Matrix { struct Part { int arena; uint32_t at; int groups; }; std::vector<Part> part; Fmt fmt{}; int nc = 0; uint32_t lut = 0; };
    struct Room { vk::Handle buffer = 0, memory = 0; void* host = nullptr; uint64_t bytes = 0, from = 0; bool cached = false, part = false; };  // from: where it begins; part: of the buffer of another room
    struct Arena { Room room; uint64_t used = 0; vk::Handle set = 0; };
    struct Push { uint32_t at, stride, extra, scales, mins, d, dmin, rows, nc, from, step_in, to, step_out; };
    inline static std::atomic<bool> alone_{false};
    Gpu() = default;
    void start(uint64_t limit, bool direct);
    void try_direct();
    bool refuse(const char* why);
    Room take(uint64_t bytes, vk::Flags usage, vk::Flags must, vk::Flags should);
    void drop(Room& r);
    uint64_t at(Block b) const { return arenas_[b.arena].room.from + uint64_t(b.at) * 4; }  // in the buffer
    void copy(vk::Commands c, Block b, const uint8_t* p, size_t bytes, bool back = false);  // out of what it sees, or into it
    bool tries(bool back);
    Arena& space(uint64_t least, uint64_t all);  // the last arena, a new one if that has not `least` bytes left; all: what is still to come
    void transfer(Block b, uint8_t* host, size_t bytes, bool there);
    vk::Handle program(int shader, const uint32_t* v, uint32_t n);
    bool look_at(size_t piece);
    void bind_sets();
    void free_sets();
    bool usual(uint32_t type, vk::Flags want) const { const vk::Flags f = memory_.type[type].flags; return (f & want) == want && f < 16; }  // memory with other flags may only be used by who has asked the driver for that
    void barrier(vk::Flags from_stage, vk::Flags to_stage, vk::Flags from, vk::Flags to);
    void check(int32_t r, const char* what) const;

    std::shared_ptr<void> library_; vk::Functions f_; vk::Instance instance_ = nullptr; vk::Physical card_ = nullptr; vk::Device device_ = nullptr; vk::Queue queue_ = nullptr, aside_ = nullptr;
    vk::Properties properties_{}; vk::Memory memory_{}; uint32_t family_ = 0, families_[2] = {};  // of queue_ and aside_
    struct Way { vk::Commands list = nullptr; vk::Handle done = 0; bool sent = false; } ways_[kWays]; std::vector<int> awaited_; vk::Handle aside_pool_ = 0;
    vk::Handle pool_ = 0, set_layout_ = 0, layout_ = 0, sets_ = 0, fence_ = 0, clock_ = 0; uint64_t clock_bits_ = 0; vk::Commands commands_ = nullptr;
    struct Program { int shader; std::vector<uint32_t> constants; vk::Handle handle; };
    std::vector<vk::Handle> shaders_; std::vector<Program> programs_; std::vector<Arena> arenas_; std::vector<Matrix> matrices_; uint64_t expected_ = 0;
    static constexpr uint64_t kPiece = uint64_t(64) << 20;  // of what it sees, locked as one, at multiples of this address
    vk::GetForeignNeeds foreign_ = nullptr; uintptr_t seen_from_ = 0, seen_end_ = 0; std::vector<Room> seen_; bool refused_ = false, returns_ = false;  // refused_: the driver takes no more
    Room up_, down_, work_, stage_; int works_ = 0; Info info_; uint64_t limit_ = 0, used_ = 0, ram_ = 0, range_ = 0; bool open_ = false, stops_ = false, plan_ = false; double took_ = 0; std::atomic<bool> lost_{false};
};

}  // namespace mk
