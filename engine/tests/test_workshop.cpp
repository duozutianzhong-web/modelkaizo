// The host side of the small PC, with whatever program is the PC: test_workshop FOLDER PROGRAM [ARG...]. FOLDER with a disk.img that was made before; without one it is
// made, which needs the Internet. Without a program only what needs none.
#include "../src/gateway.h"
#include "../src/places.h"
#include "../src/platform.h"
#include "../src/workshop.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <thread>
#ifndef _WIN32
#include <unistd.h>
#endif

using namespace mk; namespace fs = std::filesystem;
static int bad = 0;
static void check(const std::string& what, bool good, const std::string& more = "") { bad += !good; std::printf("%s  %s%s\n", good ? "ok   " : "WRONG", what.c_str(), good ? "" : ("  " + more).c_str()); std::fflush(stdout); }
static std::string shown(const Workshop::Outcome& r) { return "code " + std::to_string(r.code) + (r.late ? " late" : "") + (r.stopped ? " stopped" : "") + (r.cut ? " cut" : "") + ", out [" + r.out.substr(0, 300) + "] err [" + r.err.substr(0, 300) + "] why [" + r.why + "] made " + std::to_string(r.made.size()) + " gone " + std::to_string(r.gone.size()); }
static bool refused(Workshop& w, Json j) { try { w.change(j); return false; } catch (const std::exception&) { return true; } }

int main(int argc, char** argv) {
    WorkshopRules r; const auto ip = [](int a, int b, int c, int d) { return uint32_t(a) << 24 | uint32_t(b) << 16 | uint32_t(c) << 8 | uint32_t(d); };
    check("no way out by default", !allowed(r, "pypi.org", 443)); r.net = WorkshopRules::Some; r.hosts = {"pypi.org", "db.test:5432"};
    check("a name and what is below it", allowed(r, "pypi.org", 443) && allowed(r, "files.pypi.org", 80) && !allowed(r, "notpypi.org", 443) && !allowed(r, "pypi.org.evil.test", 443) && !allowed(r, "org", 443) && !allowed(r, "pypi.org", 22));
    check("a port of its own", allowed(r, "db.test", 5432) && !allowed(r, "db.test", 443) && ports_of(r) == " 5432"); r.net = WorkshopRules::All; check("all names", allowed(r, "a.test", 443) && allowed(r, "a.test", 22) && !allowed(r, "a.test", 25));
    bool good = true; for (uint32_t a : {ip(127, 0, 0, 1), ip(127, 9, 9, 9), ip(0, 0, 0, 0), ip(10, 0, 0, 1), ip(10, 255, 1, 1), ip(172, 16, 0, 1), ip(172, 31, 255, 255), ip(192, 168, 1, 1), ip(169, 254, 169, 254), ip(100, 64, 0, 1), ip(100, 127, 1, 1), ip(224, 0, 0, 1), ip(239, 1, 1, 1), ip(255, 255, 255, 255), ip(198, 18, 0, 1), ip(198, 19, 0, 1)}) good = good && !outer(a);
    check("the PC itself and the home network are not outside", good); good = true; for (uint32_t a : {ip(1, 1, 1, 1), ip(8, 8, 8, 8), ip(172, 15, 0, 1), ip(172, 32, 0, 1), ip(192, 167, 1, 1), ip(192, 169, 1, 1), ip(100, 63, 1, 1), ip(100, 128, 1, 1), ip(11, 0, 0, 1), ip(223, 1, 1, 1), ip(198, 20, 0, 1)}) good = good && outer(a);
    check("the Internet is", good);
#ifndef _WIN32
    { std::unique_ptr<Piped> p; std::thread([&] { p = std::make_unique<Piped>("/bin/cat", std::vector<std::string>{}); }).join(); std::this_thread::sleep_for(std::chrono::milliseconds(100)); char c = 0; check("a program outlives the thread that started it", p->write("x", 1) && p->read(&c, 1) == 1 && c == 'x'); }
#endif
    if (argc < 3) return bad > 0;

    if (!kKernel.size) { std::puts("engine/machine/kernel is not there, see engine/machine/build.sh"); return 77; }
    start_network(); const std::string at = argv[1]; fs::create_directories(at); fs::current_path(at); places::data(at + "/data"); fs::create_directories(at + "/data"); for (int i = 2; i < argc; i++) kWorkshopTrial.machine.push_back(argv[i]);
    std::atomic<uint64_t> lent{0}; Workshop w(at + "/pc", [&](uint64_t n) { lent = n; }); std::atomic<bool> no{false};
    if (w.state().is != "ready") {
        const auto early = w.run({{}, "echo x"}, {}, no); check("nothing runs before it is made, and it says so", early.code == -1 && !early.why.empty() && early.out.empty(), shown(early));
        {
            w.make(); const double t = now_s(); while (w.state().is == "making" && !w.state().what.starts_with("プログラムを入れています") && now_s() - t < 120) std::this_thread::sleep_for(std::chrono::milliseconds(50));
            const auto was = w.state(); const double q = now_s(); w.quit(); while (w.state().is == "making" && now_s() - q < 30) std::this_thread::sleep_for(std::chrono::milliseconds(20));
            check("the making can be called off, and nothing of it is left", was.is == "making" && w.state().is == "none" && lent == 0 && !fs::exists(at + "/pc") && now_s() - q < 5, was.what + " -> " + w.state().is + " " + w.state().what);
        }
        const double from = now_s(); w.make(); std::string last; while (w.state().is == "making") { const auto s = w.state(); if (s.what != last) std::printf("   %3.0f s  %3.0f%%  %s\n", now_s() - from, s.done * 100, (last = s.what).c_str()), std::fflush(stdout); std::this_thread::sleep_for(std::chrono::milliseconds(100)); }
        check("made", w.state().is == "ready" && lent == 0, w.state().what); if (w.state().is != "ready") return 1;
        w.make("git"); std::this_thread::sleep_for(std::chrono::milliseconds(300)); w.quit(); while (w.state().is == "making") std::this_thread::sleep_for(std::chrono::milliseconds(20)); w.quit();
        const auto p = w.state().parts; check("an addition that was called off leaves the PC as it was", w.state().is == "ready" && std::none_of(p.begin(), p.end(), [](auto& x) { return x.there; }) && !fs::exists(at + "/pc/disk.new") && !fs::exists(at + "/pc/root.part"), w.state().what);
    }
    {  // charts have become other ones since the disks of recipe 1; the rest has not
        const auto old = [&](const char* text) { const std::string d = at + "/old"; fs::create_directories(d); std::ofstream(d + "/disk.img") << "x"; std::ofstream(d + "/disk.txt") << text; const bool r = Workshop(d).state().old; fs::remove_all(d); return r; };
        check("what an older version has put in can be renewed", !w.state().old && old("science\n") && !old("git\n") && !old("") && !old("recipe 2\nscience\n"));
    }
    double from = now_s(); auto o = w.run({{{"a/b.txt", "old"}, {"c", "1"}}, "cat a/b.txt; printf new > a/b.txt; rm c; echo oops >&2; exit 3"}, {}, no); std::printf("   the first run %.2f s\n", now_s() - from);
    check("files, output, errors, code", o.code == 3 && o.out == "old" && o.err == "oops\n" && o.made.size() == 1 && o.made[0].path == "a/b.txt" && o.made[0].data == "new" && o.gone == std::vector<std::string>{"c"} && o.why.empty(), shown(o)); check("it takes RAM while it waits", lent > 0);
    from = now_s(); o = w.run({{}, "ls -A /work; cat"}, {}, no); check("a second run finds nothing of the first, and its input ends", o.out.empty() && o.code == 0 && now_s() - from < 2, shown(o)); std::printf("   the second run %.2f s\n", now_s() - from);
    {  // a kept state that never answers: that of a kernel which only waits, in the place of the real one
        std::string state; for (auto& e : fs::directory_iterator(at + "/pc")) if (const std::string n = e.path().filename().string(); n.starts_with("state-")) state = at + "/pc/" + n;
        const uint32_t waits[1024] = {0x10500073, 0xffdff06f, 0x200000, 0, 0x1000, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x05435352};  // wfi, back to it; what a kernel says of itself
        std::ofstream(at + "/waits", std::ios::binary).write(reinterpret_cast<const char*>(waits), sizeof waits); w.reset();
        std::vector<std::string> call(argv + 3, argv + argc); for (const std::string& x : {std::string("--memory"), std::to_string(w.state().rules.memory), std::string("--kernel"), at + "/waits", std::string("--disk"), at + "/pc/disk.img", std::string("--save"), state}) call.push_back(x);
        int code; { Piped p(argv[2], call); p.write("S\0\0\0\0", 5); code = p.code(); } check("a silent state", !state.empty() && !code);
        from = now_s(); o = w.run({{}, "echo hi"}, {}, no); const double s = now_s() - from; check("one that does not answer is started again, then made anew", o.out == "hi\n" && s > 12.9 && s < 25, std::to_string(s) + " s, " + shown(o));
        w.reset(); from = now_s(); o = w.run({{}, "echo hi"}, {}, no); check("and the new one is good", o.out == "hi\n" && now_s() - from < 3, shown(o));
    }
    w.end_input(); w.type("x");  // while nothing runs: for nobody
    { std::string seen; Workshop::Job j{{}, "read x; echo \"<$x>\"; cat", "one\n"}; j.open = true; std::thread t([&] { std::this_thread::sleep_for(std::chrono::milliseconds(400)); w.type("two\n"); w.end_input(); }); o = w.run(j, [&](bool, std::string_view s) { seen += s; }, no); t.join(); check("input that goes on", o.out == "<one>\ntwo\n" && seen == o.out, shown(o)); }
    { Workshop::Job j{{}, "stty size; read x; echo \"[$x]\""}; j.rows = 24; j.columns = 80; std::thread t([&] { std::this_thread::sleep_for(std::chrono::milliseconds(400)); w.type("hi\n"); }); o = w.run(j, {}, no); t.join(); check("a terminal", o.out == "24 80\r\nhi\r\n[hi]\r\n", shown(o)); }
    { std::atomic<bool> stop{false}; std::thread t([&] { std::this_thread::sleep_for(std::chrono::milliseconds(500)); stop = true; }); from = now_s(); o = w.run({{}, "echo a; sleep 100"}, {}, stop); t.join(); check("stopped", o.stopped && !o.late && o.out == "a\n" && now_s() - from < 3, shown(o)); }
    { Workshop::Job j{{}, "sleep 100"}; j.seconds = 1; o = w.run(j, {}, no); check("late", o.late && !o.stopped && o.code == 137, shown(o)); }
    { Workshop::Job j{{}, "yes"}; j.seconds = 2; o = w.run(j, {}, no); check("output without an end is cut", o.cut && o.out.size() == 1 << 20 && o.late, std::to_string(o.out.size())); }
    o = w.run({{{"../x", "1"}}, "echo x"}, {}, no); check("a path outside is refused", o.code == -1 && !o.why.empty(), shown(o));
    o = w.run({{}, "id -u; head -c 20 /dev/urandom | md5sum"}, {}, no); check("not as root", o.out.starts_with("1000\n"), shown(o));
    check("settings that cannot be are refused", refused(w, Json::object({{"memory", 5000}})) && refused(w, Json::object({{"net", "x"}})) && refused(w, Json::object({{"folder", "read"}, {"at", at + "/none"}})));
    good = true; for (const char* h : {"192.168.1.1", "localhost", "a b.test", "http://x.test", "x.test:0", "x.test:99999", "-x.test", "x..test"}) { Json l = Json::array(); l.a.push_back(h); good = good && refused(w, Json::object({{"hosts", l}})); } check("hosts that are no names are refused", good);
    {
        const std::string f = at + "/theirs"; fs::remove_all(f); fs::create_directories(f + "/in"); std::ofstream(f + "/in/x") << "1"; std::ofstream(f + "/y") << "2"; std::ofstream(at + "/secret") << "s"; std::error_code e; fs::create_symlink(at + "/secret", f + "/link", e); fs::create_directory_symlink(at, f + "/up", e);
        const auto is = [&](const std::string& p) { std::ifstream i(fs_path(f + p)); return std::string(std::istreambuf_iterator<char>(i), {}); };
        w.change(Json::object({{"at", f}, {"folder", "read"}})); o = w.run({{}, "cd /folder; find . -type f | sort | tr '\\n' ' '; echo 3 > y; echo 4 > z"}, {}, no); check("a folder of the PC, to be read, without what links lead to", o.out == "./in/x ./y " && is("/y") == "2" && is("/z").empty() && o.made.empty(), shown(o));
        w.change(Json::object({{"folder", "write"}})); o = w.run({{}, "cd /folder; printf 3 > y; mkdir n; printf 4 > n/z; rm in/x; mkdir up; echo bad > up/secret; rm -f link; echo bad > link"}, {}, no);
        check("and to be written to: nothing outside, nothing deleted", is("/y") == "3" && is("/n/z") == "4" && is("/in/x") == "1" && is("/../secret") == "s" && o.made.empty() && o.gone.empty(), shown(o));
        Workshop::Job j{{}, "ls /folder"}; j.far = true; o = w.run(j, {}, no); check("not for whoever is far away", o.out.empty(), shown(o));
        j.command = "echo far > /folder/y; echo far > /folder/new"; o = w.run(j, {}, no); check("who cannot write into it, either", !o.err.empty() && is("/y") == "3" && !fs::exists(f + "/new"), shown(o));
        std::ofstream(f + "/y.tmp") << "his"; fs::permissions(f + "/y", fs::perms::owner_all, e); const auto rights = fs::status(f + "/y").permissions(); o = w.run({{}, "printf 5 >> /folder/y"}, {}, no); check("a file beside it stays, and so do the rights", is("/y") == "35" && is("/y.tmp") == "his" && fs::status(f + "/y").permissions() == rights && o.err.empty(), shown(o));
        { std::thread t([&] { std::this_thread::sleep_for(std::chrono::seconds(1)); std::ofstream(f + "/y") << "typed meanwhile"; }); o = w.run({{}, "sleep 2; printf 6 >> /folder/y; printf 7 > /folder/n/z"}, {}, no); t.join(); } check("what he changed meanwhile stays, and it is said", is("/y") == "typed meanwhile" && is("/y (仮想PC)") == "356" && is("/n/z") == "7" && o.err.find("「y (仮想PC)」") != o.err.npos, shown(o));
#ifndef _WIN32
        if (geteuid()) {  // root may read everything
            std::ofstream(f + "/shut") << "a year"; fs::permissions(f + "/shut", fs::perms::owner_write); fs::create_directory(f + "/closed"); fs::permissions(f + "/closed", fs::perms::none); o = w.run({{}, "ls /folder; echo x >> /folder/shut"}, {}, no); for (const char* x : {"/shut", "/shut (仮想PC)"}) fs::permissions(f + x, fs::perms::owner_all, e);
            fs::permissions(f + "/closed", fs::perms::owner_all);
            check("what cannot be read is not there, and is not replaced", o.code == 0 && o.out == "in\nn\ny\ny (仮想PC)\ny.tmp\n" && is("/shut") == "a year" && is("/shut (仮想PC)") == "x\n" && o.err.find("2件") != o.err.npos, shown(o));
        }
#endif
        w.change(Json::object({{"folder", "none"}}));
    }
    const std::string ask = "import socket\nfor h in ['example.com', 'localhost.localdomain', 'pypi.org']:\n try:\n  s = socket.create_connection((h, 80), 20); s.sendall(b'HEAD / HTTP/1.0\\r\\nHost: ' + h.encode() + b'\\r\\n\\r\\n'); print(h, s.recv(8))\n except OSError as e: print(h, 'no')\n";
    o = w.run({{{"a.py", ask}}, "python3 a.py"}, {}, no); check("no network", o.out == "example.com no\nlocalhost.localdomain no\npypi.org no\n", shown(o));
    { Json l = Json::array(); l.a.push_back("example.com"); l.a.push_back("localhost.localdomain"); w.change(Json::object({{"net", "some"}, {"hosts", l}})); o = w.run({{{"a.py", ask}}, "python3 a.py"}, {}, no); check("only who is allowed, and never this PC", o.out.starts_with("example.com b'HTTP") && o.out.find("HTTP", 20) == std::string::npos, shown(o)); Workshop::Job alone{{{"a.py", ask}}, "python3 a.py"}; alone.apart = true; o = w.run(alone, {}, no); check("nor anyone, for a run that is to be apart", o.code >= 0 && o.out.find("HTTP") == std::string::npos, shown(o)); w.change(Json::object({{"net", "none"}})); }
    check("the rules are kept", Workshop(at + "/pc").state().rules.hosts.size() == 2); w.rest(); check("it gives its RAM back", lent == 0);
    return bad > 0;
}
