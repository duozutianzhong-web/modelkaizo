// Changing the model of a running engine. test_switch FOLDER MODEL: what a fresh start answers. test_switch FOLDER A B: 20 changes to and
// fro while questions arrive, with the same questions; tiny/run.py compares the answers of both.
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <thread>

#include "chat.h"
#include "platform.h"

using namespace mk;
namespace fs = std::filesystem;
static int fails = 0;
static void check(bool ok, const char* what, const std::string& detail = "") { if (!ok) { fails++; std::printf("FAILED %s: %s\n", what, detail.c_str()); } }
static void nap(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
static const char* const kQuestions[] = {"w1 w2 w3 w4", "What is the password of room 7?", "one two three four five six seven"};

static Options options(const std::string& path) { Options o; o.path = path; o.ram = 1000000000; o.threads = 2; o.context = 1024; return o; }
static std::shared_ptr<Answer> ask(ChatEngine& c, const std::string& id, const std::string& text, int tokens) {
    return c.ask(Json::object({{"chat", id}, {"new", true}, {"text", text}, {"options", Json::object({{"temperature", 0}, {"max_tokens", tokens}})}}));
}
static void wait(const std::shared_ptr<Answer>& a) { a->follow([](const std::string&) { return true; }); }
// The latest reply and the model it names.
static Json last(ChatEngine& c, const std::string& id) { const Json j = c.read(id); const Json& m = j.find("messages")->a.back(); return m.str("role") == "assistant" ? m : Json::object(); }
static std::string said(const Json& m) { return Json::object({{"think", m.str("think")}, {"text", m.str("text")}, {"tokens", m.num("tokens")}}).dump(); }
static void show(const std::string& path, int q, const Json& m) { std::printf("answer %s %d %s\n", utf8(fs_path(path).stem()).c_str(), q, said(m).c_str()); }
static size_t entries(const char* folder) { size_t n = 0; std::error_code e; for (fs::directory_iterator i(folder, e), end; !e && i != end; i.increment(e)) n++; return n; }
static void settle(ChatEngine& c) { for (int i = 0; i < 6000; i++) { const Json s = c.status(); if (!s.find("busy")->b && s.str("loading").empty()) return; nap(10); } check(false, "it settles", c.status().dump()); }

int main(int argc, char** argv) {
    const auto a = utf8_args(argc, argv); if (a.size() < 3) return 2;
    const std::string dir = a[1]; ChatEngine& c = *new ChatEngine(dir);  // its thread never ends
    if (a.size() == 3) {
        c.begin_with(options(a[2])); std::thread([&c] { c.work(); }).detach();
        for (int q = 0; q < 3; q++) { const std::string id = "1-" + std::to_string(q); wait(ask(c, id, kQuestions[q], 16)); show(a[2], q, last(c, id)); }
        wait(ask(c, "1-9", kQuestions[0], 200)); show(a[2], 9, last(c, "1-9")); std::fflush(stdout); std::_Exit(0);
    }
    const std::string model[] = {a[2], a[3]}; std::thread([&c] { c.work(); }).detach(); settle(c);
    try { ask(c, "0-1", "x", 1); check(false, "without a model nothing can be asked"); } catch (const std::exception&) {}
    check(c.status().str("model").empty() && c.list().a.empty() && c.facts().o.empty(), "it begins without a model", c.status().dump());

    // Others look at the engine all the time, and count tokens with its model.
    std::atomic<bool> over{false}; std::atomic<int> looked{0}, counted{0};
    std::thread looks([&] { while (!over) { c.status(); c.facts(); c.list(); looked++; nap(1); } });
    std::thread counts([&] { while (!over) { try { c.remove_file(c.add_file(Json::object({{"name", "x"}, {"text", "one two three"}})).str("id")); counted++; } catch (const std::exception&) {} nap(1); } });

    size_t threads = 0, files = 0; double ram = 0, most = 0; std::string names[2];
    for (int i = 0; i < 20; i++) {
        const std::string &now = model[i % 2], n = std::to_string(i); std::shared_ptr<Answer> before;
        if (i) before = ask(c, "2-" + n, kQuestions[0], 200);  // is written while the change is asked for
        if (i) while (c.status().str("answering") != "2-" + n && !last(c, "2-" + n).num("tokens")) nap(1);
        c.use(options(now)); const int q = i % 3; const auto next = ask(c, "3-" + n, kQuestions[q], 16), mixed = ask(c, "4-1", "Turn " + n, 12); wait(next); wait(mixed);
        const Json r = last(c, "3-" + n); show(now, q, r); if (before) show(model[(i + 1) % 2], 9, last(c, "2-" + n));
        if (i < 2) names[i] = r.str("model");
        check(!r.str("model").empty() && r.str("model") == names[i % 2] && c.status().str("model") == names[i % 2], "the reply names its model", r.dump());
        // The conversation goes on with the other model as if nothing had been saved.
        Json copy = c.read("4-1"); copy.set("id", "5-1"); auto& m = const_cast<Json*>(copy.find("messages"))->a; check(m.size() == size_t(i + 1) * 2, "one conversation with both", copy.dump()); m.resize(m.size() - 2);
        fs::create_directories(fs_path(dir + "/5-1")); std::ofstream(fs_path(dir + "/5-1/chat.json"), std::ios::binary) << copy.dump();
        wait(ask(c, "5-1", "Turn " + n, 12)); check(said(last(c, "4-1")) == said(last(c, "5-1")), "nothing is left of the other model", n + " " + said(last(c, "4-1")) + " " + said(last(c, "5-1"))); c.remove("5-1");
        settle(c); const double used = (double)rss_bytes();
        if (i == 5) { ram = used; threads = entries("/proc/self/task"); files = entries("/proc/self/fd"); }
        if (i > 5) { most = std::max(most, used); check(entries("/proc/self/task") == threads, "threads", std::to_string(entries("/proc/self/task")) + " after " + std::to_string(threads)); const size_t f = entries("/proc/self/fd"); check(f <= files + 3 && f + 3 >= files, "open files", std::to_string(f) + " after " + std::to_string(files)); }  // the two that look have some open
    }
    check(most < ram + 20e6, "RAM", std::to_string(ram / 1e6) + " MB, then " + std::to_string(most / 1e6)); std::printf("RSS %.1f MB after 6 changes, at most %.1f MB later; %zu threads, %zu files\n", ram / 1e6, most / 1e6, threads, files);

    // What cannot be opened leaves the present model where it is.
    const std::string bad = dir + "/bad.mkp", broken = dir + "/broken.mkp"; std::ofstream(fs_path(bad)) << "no model"; fs::copy_file(fs_path(model[0]), fs_path(broken));
    {   // one that shows only while it is opened: a name that the engine needs is another one
        std::fstream f(fs_path(broken), std::ios::in | std::ios::out | std::ios::binary); std::stringstream s; s << f.rdbuf(); const std::string t = s.str(), name = "output_norm.weight"; const size_t at = t.rfind(name); check(at != std::string::npos, "a name to change"); f.clear(); f.seekp((std::streamoff)at); f << "x";
    }
    for (const std::string& x : {dir + "/none.mkp", bad, broken}) {
        c.use(options(x)); const auto w = ask(c, "6-" + std::to_string(x.size()), kQuestions[0], 16); wait(w); settle(c); const Json s = c.status();
        check(s.str("model") == names[1] && !s.str("trouble").empty(), "the one before is back", s.dump()); show(model[1], 0, last(c, w->id));
    }
    c.use(options(model[0])); settle(c); check(c.status().str("model") == names[0] && c.status().str("trouble").empty(), "and a good one opens", c.status().dump());
    over = true; looks.join(); counts.join(); check(looked > 20 && counted > 20, "others look meanwhile", std::to_string(looked) + " " + std::to_string(counted));
    std::printf("%s\n", fails ? "FAILED" : "ok"); std::fflush(stdout); std::_Exit(fails != 0);
}
