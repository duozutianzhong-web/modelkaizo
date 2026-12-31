// In place of src/workshop.cpp, for tests of the chat: no PC, but this one. Every command runs here, with the rights of who has started the test. So it is only for a computer that is there for nothing else.
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <thread>

#include "chat.h"
#include "workshop.h"

namespace fs = std::filesystem;
namespace mk {
struct Workshop::Inside { std::string folder; std::function<void(uint64_t)> lend; std::mutex one; WorkshopRules rules; std::string is = "ready"; };
Workshop::Workshop(std::string folder, std::function<void(uint64_t)> lend) : in_(new Inside) {
    in_->folder = std::move(folder); in_->lend = std::move(lend); if (const char* f = std::getenv("MK_FAR")) kFar = std::atof(f); const char* e = std::getenv("MK_BENCH"); const std::string how = e ? e : ""; if (how == "none") in_->is = "none"; if (how == "ask") in_->rules.use = WorkshopRules::Ask; if (how == "never") in_->rules.use = WorkshopRules::Never;
}
Workshop::~Workshop() = default;
Workshop::State Workshop::state() const { State s; s.is = in_->is; s.rules = in_->rules; return s; }
Json Workshop::told() const { return Json::object({{"is", in_->is}}); }
void Workshop::change(const Json&) {} void Workshop::make(const std::string&) {} void Workshop::quit() {}
void Workshop::reset() {} void Workshop::remove() {} void Workshop::type(std::string_view) {} void Workshop::end_input() {} void Workshop::resize(int, int) {} void Workshop::rest() {}
static std::string text_of(const fs::path& p) { std::ifstream f(p, std::ios::binary); std::stringstream s; s << f.rdbuf(); return s.str(); }
Workshop::Outcome Workshop::run(const Job& job, const Live& live, const std::atomic<bool>& stop) {
    std::lock_guard<std::mutex> l(in_->one); Outcome r; char name[] = "/tmp/mk-bench-XXXXXX"; const fs::path root = mkdtemp(name), work = root / "work"; fs::create_directory(work); if (in_->lend) in_->lend(uint64_t(in_->rules.memory) << 20);
    for (auto& f : job.files) { fs::create_directories((work / f.path).parent_path()); std::ofstream(work / f.path, std::ios::binary) << f.data; } std::ofstream(root / "in", std::ios::binary) << job.input;
    int out[2], err[2]; if (pipe(out) || pipe(err)) return r; const auto t0 = std::chrono::steady_clock::now(); const auto took = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); };
    const pid_t p = fork(); if (!p) { setpgid(0, 0); if (chdir(work.c_str())) _exit(126); dup2(open((root / "in").c_str(), O_RDONLY), 0); dup2(out[1], 1); dup2(err[1], 2); for (int i = 3; i < 200; i++) close(i); setenv("PYTHONDONTWRITEBYTECODE", "1", 1); if (job.apart) setenv("APART", "1", 1); execl("/bin/sh", "sh", "-c", job.command.c_str(), (char*)nullptr); _exit(127); }
    close(out[1]); close(err[1]); pollfd fd[2] = {{out[0], POLLIN, 0}, {err[0], POLLIN, 0}}; const double most = job.seconds ? job.seconds : in_->rules.seconds;
    while (fd[0].fd >= 0 || fd[1].fd >= 0) {
        if (stop) r.stopped = true; if (took() > most) r.late = true; if (r.stopped || r.late) { kill(-p, SIGKILL); break; }
        poll(fd, 2, 50); for (int i = 0; i < 2; i++) if (fd[i].fd >= 0 && fd[i].revents) { char b[65536]; const ssize_t n = read(fd[i].fd, b, sizeof b); if (n <= 0) { fd[i].fd = -1; continue; } std::string& to = i ? r.err : r.out; if (to.size() < (1 << 20)) to.append(b, n), live(i, {b, size_t(n)}); else r.cut = true; }
    }
    close(out[0]); close(err[0]); int s = 0; waitpid(p, &s, 0); r.code = WIFEXITED(s) ? WEXITSTATUS(s) : 128 + WTERMSIG(s); r.seconds = took();
    for (auto& e : fs::recursive_directory_iterator(work)) if (e.is_regular_file()) { const std::string path = fs::relative(e.path(), work).string(), data = text_of(e.path()); bool same = false; for (auto& f : job.files) same = same || (f.path == path && f.data == data); if (!same) r.made.push_back({path, data}); }
    for (auto& f : job.files) if (!fs::exists(work / f.path)) r.gone.push_back(f.path);
    for (auto* s : {&r.out, &r.err}) for (size_t i; (i = s->find(root.string())) != s->npos;) s->erase(i, root.string().size());
    std::error_code ec; fs::remove_all(root, ec); if (in_->lend) in_->lend(0); return r;
}
}  // namespace mk
