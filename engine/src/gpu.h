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
    struct Matrix { struct Part { int arena; uint32_t at; int rows; }; std::vector<Part> part; Fmt fmt{}; int nr = 0, nc = 0; };  // parts: a matrix may be larger than what the card can look at at once
    static constexpr int kAtOnce = 8;  // vectors in one reading of the weights

    static std::vector<Info> list(std::string& why);
    // The card with the number `which` in list(), -1: the best real one. `limit`: bytes of its memory to use at most, 0: 80% of what is free. `plain`: without the
    // fast integer instructions, to test what older cards run.
    static std::unique_ptr<Gpu> open(int which, uint64_t limit, std::string& why, bool plain = false);
    ~Gpu();
    const Info& info() const { return info_; }
    uint64_t left() const { return limit_ - used_; }
    static bool takes(Fmt f) { return f == Fmt::K5 || f == Fmt::K6 || f == Fmt::B8 || f == Fmt::BF; }

    Matrix put(const QMat& m);  // copies the weights over; throws GpuError if there is no room
    // Room for vectors, on the card and for the way there and back. Offsets are in bytes and multiples of 4.
    void work(size_t bytes);
    uint8_t* there() { return static_cast<uint8_t*>(up_.host); }           // written here, then sent with up()
    const uint8_t* back() const { return static_cast<const uint8_t*>(down_.host); }  // to be read here after run()
    // One list of steps, then run(). Steps may overlap unless a then() stands between them.
    void begin();
    void up(size_t at, size_t bytes);
    void product(const Matrix& m, size_t from, size_t step_in, int n, size_t to, size_t step_out);  // vectors as put_input() leaves them
    // Other programs of gpu/, each made once for its constants. All see an arena as binding 0 and the working memory as binding 1.
    struct Words { const uint32_t* at; size_t bytes; };
    int program(Words words, const std::vector<uint32_t>& constants);
    template <class T> void step(int program, const T& push, uint32_t x, uint32_t y = 1, int arena = 0) { static_assert(sizeof(T) <= kPush); step(program, &push, sizeof push, x, y, arena); }  // x, y: groups
    void then();
    void down(size_t at, size_t bytes);
    void run();
    int keep(uint64_t bytes);  // an arena for what stays on the card, such as an attention memory. throws GpuError if there is no room
    void up_to(int arena, uint64_t at, size_t from, size_t bytes);  // from the way there, `from`, into an arena
    void down_from(int arena, uint64_t at, size_t to, size_t bytes);
    static size_t input_bytes(Fmt f, int nc) { return f == Fmt::BF ? size_t(nc) * 4 : size_t(nc) + nc / 32 * 4 + nc / 16 * 4; }
    static void put_input(Fmt f, int nc, const QInput& in, uint8_t* to);

private:
    struct Room { vk::Handle buffer = 0, memory = 0; void* host = nullptr; uint64_t bytes = 0; };
    struct Arena { Room room; uint64_t used = 0; vk::Handle set = 0; };
    struct Push { uint32_t at, stride, extra, scales, mins, d, dmin, rows, nc, from, step_in, to, step_out; };
    struct Made { const uint32_t* words; std::vector<uint32_t> constants; vk::Handle handle; };
    static constexpr uint32_t kPush = 128;  // what every card takes
    Gpu() = default;
    void step(int program, const void* push, size_t bytes, uint32_t x, uint32_t y, int arena);
    vk::Handle make(Words words, const std::vector<uint32_t>& constants);
    int add_arena(uint64_t bytes);
    void start(uint64_t limit);
    Room take(uint64_t bytes, vk::Flags usage, vk::Flags must, vk::Flags should);
    void drop(Room& r);
    vk::Handle program(Fmt f, int n);
    void bind_sets();
    void barrier(vk::Flags from_stage, vk::Flags to_stage, vk::Flags from, vk::Flags to);
    void check(int32_t r, const char* what) const;

    std::shared_ptr<void> library_; vk::Functions f_; vk::Instance instance_ = nullptr; vk::Physical card_ = nullptr; vk::Device device_ = nullptr; vk::Queue queue_ = nullptr;
    vk::Properties properties_{}; vk::Memory memory_{}; uint32_t family_ = 0;
    vk::Handle pool_ = 0, set_layout_ = 0, layout_ = 0, shader_ = 0, sets_ = 0, fence_ = 0; vk::Commands commands_ = nullptr;
    std::vector<std::pair<uint32_t, vk::Handle>> programs_; std::vector<Made> made_; std::vector<Arena> arenas_;
    Room up_, down_, work_; Info info_; uint64_t limit_ = 0, used_ = 0, range_ = 0; bool open_ = false;
};

}  // namespace mk
