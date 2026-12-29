// A whole virtual PC: the processor of cpu.h with memory, a clock, disks, consoles and a source of chance, at the addresses of
// QEMU's `virt`, so that the same kernel starts in both. It has no network card: what the guest may reach goes through a port. What the firmware of a real board would answer (SBI) is answered here.
#pragma once
#include "../platform.h"
#include "cpu.h"
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>

namespace mk::vm {

struct Parts {
    uint64_t ram = 256ull << 20;
    std::string kernel, initrd, words = "console=hvc0 quiet";  // words: for the kernel. A kernel is an uncompressed `Image`
    std::vector<std::string> disks; std::string out;           // vda, vdb... only to be read; out: one more, the last, that is written, of the size it has
    uint32_t hot = 32;                                         // so often a part of a program runs before it is translated; 0: all is interpreted
    std::vector<std::string> ports;                            // of the console, after the console itself, by the names the guest finds them under
};
constexpr int kSerial = 255;                                   // the port that stands for the serial line, on which a kernel speaks before anything else works

class Pc : Bus {
public:
    explicit Pc(const Parts& p);
    ~Pc();
    // Called from within run().
    std::function<void(int port, const uint8_t* p, size_t n)> said;
    // From any thread. What the guest has not opened yet waits for it.
    void type(int port, std::string bytes) { post({0, port, std::move(bytes)}); }
    void stop() { halt_ = true; post({1, 0, {}}); }
    void at_rest(std::function<void()> f) { post({2, 0, {}, std::move(f)}); }  // f runs between two instructions
    // Until the guest switches itself off (true) or stop() (false).
    bool run();
    // Everything but the disks. load() needs a PC of the same parts; its clock goes on from where it was, its calendar is the present one.
    void save(const std::string& file); void load(const std::string& file);
    uint64_t instructions() const { return cpu_.retired; }

private:
    struct Queue { uint32_t size = 0, ready = 0; uint64_t table = 0, offered = 0, used = 0; uint16_t seen = 0, done = 0; };
    static constexpr int kQueues = 16, kDevices = 8;  // the console, chance, then disks
    enum Kind : uint32_t { kNone = 0, kDisk = 2, kConsole = 3, kChance = 4 };
    struct Device { uint32_t kind = 0, status = 0, irq = 0, their = 0, ours = 0, queue = 0; uint64_t agreed = 0; Queue q[kQueues]; };  // virtio-mmio, version 2
    struct Piece { uint8_t* p; uint32_t n; uint64_t at; bool ours; };  // ours: to be written by the device
    struct Event { int kind, port; std::string bytes; std::function<void()> f = {}; };

    bool load(uint64_t at, int bytes, uint64_t& v) override; bool store(uint64_t at, int bytes, uint64_t v) override;
    uint32_t read(Device& d, uint32_t at); void write(Device& d, uint32_t at, uint32_t v); void config(const Device& d, uint8_t* c) const; uint64_t offers(const Device& d) const;
    uint8_t* ram(uint64_t at, uint64_t n) { return at >= kRam && at - kRam <= size_ && n <= size_ - (at - kRam) ? ram_ + (at - kRam) : nullptr; }
    bool take(Device& d, int queue, uint16_t& head, std::vector<Piece>& chain); void give(Device& d, int queue, uint16_t head, uint32_t written);
    void notified(Device& d, int queue); void disk(Device& d); void deliver(); void control(uint32_t id, uint16_t event, uint16_t value, const std::string& name = {});
    bool fill(Device& d, int queue, std::string& bytes, bool whole);
    uint32_t plic(uint32_t at, bool write, uint32_t v); uint32_t claim(bool taking); void lines();
    uint8_t serial(uint32_t at, bool write, uint8_t v);
    void firmware(); std::string tree(const Parts& p, uint64_t initrd, uint64_t end) const;
    uint64_t now() const; void post(Event e); bool events();
    template <class F> void state(F&& f);

    const uint64_t size_; uint8_t* const ram_; Cpu cpu_; File disks_[kDevices]; const int writable_; const std::vector<std::string> ports_;  // writable_: the device that is `out`
    Device devices_[kDevices]; uint64_t timer_ = ~0ull, start_ = 0, began_;  // start_: what the clock of the guest showed at began_
    uint32_t priority_[32] = {}, enabled_[2] = {}, threshold_[2] = {}, claimed_ = 0;
    uint8_t line_[8] = {}, empty_told_ = 0;                            // the serial line: its registers; whether "all sent" was asked for and told
    uint8_t open_[32] = {}; int ended_ = 0;                            // ports the guest has opened; 1 by the guest, 2 by us
    std::deque<std::string> typed_[32], controls_; std::string serial_in_;
    std::mutex m_; std::condition_variable came_; std::deque<Event> posted_; std::atomic<bool> news_{false}, halt_{false};  // halt_: also ends the work on a long queue
};

// The command `machine`: a PC as a child process.
//   modelkaizo machine --kernel FILE | --from FILE  [--disk FILE]... [--out FILE] [--memory MB] [--save FILE] [--append WORDS] [--initrd FILE] [--serial 1] [--translate 0]
// Its standard input and output are the bytes of the port `modelkaizo`, both ways in frames of 1 byte kind, 4 bytes length (low byte first), body.
// One kind is for the program and not for the guest: `S` stores the state into the file of --save and ends. The console goes to the standard error.
// When the input ends, the machine ends. It returns 0 if the guest switched itself off, the state was stored or the input ended; else 1, with the reason in
// the standard error. A state that --from continues needs the same memory and disks. --serial 1: input and output are the serial line, for a person.
// --translate 0: everything is interpreted.
int machine_command(const std::vector<std::string>& args);

}  // namespace mk::vm
