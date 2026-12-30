// The very small PC inside the program in which the AI and the user run code: what it may do, making its disk, and running things in it. The PC
// itself is a program of its own (engine/src/machine), so that nothing in it can reach or stop this one; see engine/WORKSHOP.md.
#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "json.h"

namespace mk {

struct Kernel { const unsigned char* data; size_t size; };
extern const Kernel kKernel;  // of the PC, built into the program from engine/machine/kernel; size 0 if that was not there
struct WorkshopTrial { std::vector<std::string> machine; };
extern WorkshopTrial kWorkshopTrial;  // for tests: another program in the place of `modelkaizo machine`

// What it may do. In the settings file: pc_use, pc_net, pc_hosts, pc_folder, pc_folder_at, pc_memory, pc_seconds.
struct WorkshopRules {
    enum Use { Free, Ask, Never } use = Free;                    // by the AI. Ask: the chat asks before every run
    enum Net { None, Some, All } net = None;                     // never the PC itself nor its home network, whatever stands here
    std::vector<std::string> hosts;                              // for Some: names such as "pypi.org", with all below them; "name:port" for other ports than 80 and 443
    enum Folder { No, Read, Write } folder = No; std::string at;  // of the PC; seen as /folder
    int memory = 256, seconds = 60;                              // MB, 128 to 1024; of one run, 10 to 600
};

class Workshop {
public:
    struct File { std::string path, data; };  // path: below /work, with "/", no ".."; 16 MB a file, 64 MB in all, 2,000 files
    // command goes to `sh -c` in /work, where exactly `files` lie then, as an ordinary user without rights. seconds: 0, or fewer than the rules allow.
    // rows, columns: not 0 for a terminal: then all output is `out`, and type() is the keyboard.
    // open: after `input` its standard input goes on with type(), until end_input(); otherwise it ends there. A terminal is always open.
    // far: asked for through the relay. Then without network and folder.
    struct Job { std::vector<File> files; std::string command, input; int seconds = 0, rows = 0, columns = 0; bool far = false, open = false, apart = false; };  // apart: without the network, whatever the settings say
    // code: of the command, 128 + N if signal N ended it, -1 if it never ran, and then why says so, for people. late: its time was over. stopped: by `stop`.
    // made: files that are new or changed; gone: those that it deleted. cut: more output than 1 MB, or files beyond the limits: the rest is missing.
    struct Outcome { int code = -1; bool late = false, stopped = false, cut = false; std::string out, err, why; std::vector<File> made; std::vector<std::string> gone; double seconds = 0; };
    using Live = std::function<void(bool error, std::string_view)>;  // output as it comes, from the thread that called run(). Bytes, not always whole letters

    // is: "none" not made yet, "making" (what: for people, done: 0 to 1), "ready", "running", "broken" (what: why; make() mends it).
    // disk: bytes that it takes. parts: what can be added.
    struct Part { std::string id, title, about; uint64_t bytes = 0; bool there = false; };
    struct State { std::string is, what; double done = 0; uint64_t disk = 0; bool old = false; std::vector<Part> parts; WorkshopRules rules; };

    // folder: where its disk lies. lend: called with the bytes of RAM that it is about to take, and with 0 once they are free again, so that the
    // program stays within its limit.
    explicit Workshop(std::string folder, std::function<void(uint64_t)> lend = {});
    ~Workshop();
    State state() const;
    Json told() const;                          // the same for the page: {is, what, done, disk, parts: [{id, title, about, bytes, there}], rules: {use, net, hosts, folder, at, memory, seconds}}
    void change(const Json& rules);             // as in told(), any part of it; keeps them. Throws, for people, if something in it cannot be
    void make(const std::string& part = "");    // begins to load and make it, or the addition `part`, on a thread of its own; state() tells how it goes
    void quit();                                // what is being made is no longer wanted: a PC that was there before stays as it was, else nothing of it is left
    void reset();                               // as it was when it was made: ends what runs in it
    void remove();                              // deletes all of it from the disk
    Outcome run(const Job& job, const Live& live, const std::atomic<bool>& stop);  // one at a time, a second one waits. Does not ask: `use` is for the caller
    void type(std::string_view text);           // to the command that runs, as its standard input. This, end_input() and resize() are kept for it if it has not begun yet
    void end_input();                           // no more of it
    void resize(int rows, int columns);         // the terminal
    void rest();                                // ends the PC that waits for the next run, and gives its RAM back

private:
    struct Inside; std::unique_ptr<Inside> in_;
};

}  // namespace mk
