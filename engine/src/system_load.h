// How busy the computer is, for the page /monitor. One light thread looks about once a second and remembers the last ten minutes;
// nothing here ever waits for the thread that answers, or makes it wait.
#pragma once
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "activity.h"
#include "json.h"

namespace mk {

// What does not change while the program runs. Negative or empty: cannot be measured here.
struct Machine {
    std::string cpu;
    int cores = 0, threads = 0;
    double ram = -1;
    double cpu_limit = -1, ram_limit = -1;  // if this is a container with less than the machine: processors, bytes
    double up = -1;                         // seconds the computer had been running at the start
};
struct Load {
    double at = 0;                          // by now_s()
    double cpu = -1, own_cpu = -1;          // per cent of all processors together
    std::vector<float> each;                // per cent of every logical processor
    double mhz = -1, waiting[3] = {-1, -1, -1};  // Linux: programs that compute or want to, on average over 1, 5 and 15 minutes
    double ram_free = -1, own_ram = -1, limit_used = -1;
    double own_read = -1, all_read = -1;    // bytes per second from disks: this program, the whole computer
    double disk = -1, disk_free = -1;       // of the disk with the conversations: what can be used in all, what is left
};

class SystemLoad {
public:
    explicit SystemLoad(const std::string& folder);  // whose disk is watched
    ~SystemLoad();
    const Machine& machine() const { return machine_; }
    Load measure();  // the shares of time are those since the last call

private:
    struct Counters { double at = 0, own = -1, own_read = -1, all_read = -1; std::vector<std::pair<double, double>> cpus; };  // cpus: busy and all time, first of the computer, then of each processor
    void count(Counters& c) const;
    struct Places;  // where Linux keeps the numbers
    std::unique_ptr<Places> places_;
    Machine machine_; Counters last_; std::string folder_; Load disk_; int turn_ = 0;
};

class Monitor {
public:
    static constexpr int kKeep = 600;  // measurements
    // facts: goes into every answer as "model". budget: bytes of RAM the program may use.
    Monitor(const Activity& a, Json facts, double budget, const std::string& folder, double every = 1);
    ~Monitor();
    // The latest measurement and the history from the measurement `from` on. What the model does is told in full to the owner of the PC, about
    // his own answer to the person it is written for, and to others only as "busy".
    enum Who { Owner, Asker, Stranger };
    Json json(int64_t from = 0, Who who = Owner) const;

private:
    struct Point { float cpu, own_cpu, ram, own_ram, read, speed; int what; };
    void watch();
    const Activity& a_; const Json facts_; const double budget_, every_, started_ = now_s(); const int64_t run_;
    SystemLoad load_;
    mutable std::mutex m_; std::condition_variable wake_; bool over_ = false;
    Load now_; std::vector<Point> points_; int64_t count_ = 0;  // point i is at i % kKeep
    std::thread thread_;
};

}  // namespace mk
