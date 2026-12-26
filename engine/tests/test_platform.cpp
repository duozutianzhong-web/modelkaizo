// Files under names in any language, reads that do not begin or end with a page, and replacing a file that somebody is reading.
#include <chrono>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <thread>

#include "platform.h"

#ifdef _WIN32
#include <windows.h>
#include <tlhelp32.h>
#endif

using namespace mk;
static int bad = 0;
static void check(bool ok, const char* what) { std::printf("%s %s\n", ok ? "ok  " : "FAIL", what); bad += !ok; }

#ifdef _WIN32
// How many programs run that the process `id` has started.
static int children(DWORD id) {
    const HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0); PROCESSENTRY32W e{}; e.dwSize = sizeof e; int n = 0;
    for (BOOL more = Process32FirstW(s, &e); more; more = Process32NextW(s, &e)) n += e.th32ParentProcessID == id && !lstrcmpiW(e.szExeFile, L"ping.exe");
    CloseHandle(s); return n;
}
static void on_windows() {
    const auto awake = [] { const EXECUTION_STATE was = SetThreadExecutionState(ES_CONTINUOUS); SetThreadExecutionState(was | ES_CONTINUOUS); return (was & ES_SYSTEM_REQUIRED) != 0; };
    { Working one; { Working two; } check(awake(), "the PC stays awake while it works"); } check(!awake(), "and not afterwards");
    // This program once more, which starts another one and is torn away.
    wchar_t self[1024]; GetModuleFileNameW(nullptr, self, 1024); std::wstring line = L"\"" + std::wstring(self) + L"\" child"; STARTUPINFOW s{}; s.cb = sizeof s; PROCESS_INFORMATION p{};
    if (!CreateProcessW(self, line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &s, &p)) return check(false, "it can start itself");
    DWORD code = 0; WaitForSingleObject(p.hProcess, 20000); GetExitCodeProcess(p.hProcess, &code); int left = 1; for (int i = 0; i < 100 && left; i++) { left = children(p.dwProcessId); if (left) Sleep(50); }
    check(code == 7 && !left, "a program it has started ends with it"); CloseHandle(p.hThread); CloseHandle(p.hProcess);
}
#endif

int main(int argc, char**) {
    start_program();
#ifdef _WIN32
    if (argc > 1) { std::string out; int asked = 0; run_program({"ping", "-n", "60", "127.0.0.1"}, "", out, [&] { if (++asked > 50) TerminateProcess(GetCurrentProcess(), children(GetCurrentProcessId()) == 1 ? 7 : 8); return false; }); return 9; }
    on_windows();
#else
    (void)argc; { Working working; }
#endif
    const auto dir = std::filesystem::temp_directory_path() / fs_path("mk 会話 " + std::to_string((unsigned long long)std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(dir); const std::string path = utf8(dir / fs_path("模型①.bin"));
    std::vector<uint8_t> want(5 * kPage + 1000); for (size_t i = 0; i < want.size(); i++) want[i] = uint8_t(i * 7 + i / 251);
    {
        File f; f.create(path); f.write_at(want.data(), want.size(), 0); f.sync(); check(f.size() == want.size() && std::filesystem::exists(fs_path(path)), "a file with a Japanese name is written");
    }
    {
        File one, direct; one.open(path, kOneWay); direct.open(path, true); std::vector<uint8_t> got(want.size()); bool ok = true;
        for (auto [from, n] : {std::pair<size_t, size_t>{0, want.size()}, {1, 10}, {kPage - 3, 6}, {kPage + 5, 2 * kPage}, {want.size() - 7, 7}}) { one.read_at(got.data(), n, from); ok = ok && !std::memcmp(got.data(), &want[from], n); }
        check(ok, "any part of it can be read");
        Buffer b(6 * kPage); direct.read_at(b.p, b.n, 0); check(!std::memcmp(b.p, want.data(), want.size()), "whole pages can be read past its end");
        ok = false; try { one.read_at(got.data(), 10, want.size() - 5); } catch (const std::runtime_error&) { ok = true; } check(ok, "a read that needs more than there is fails");
    }
    {
        File w, r; w.open_rw(path, kOneWay); r.open(path, true); std::vector<uint8_t> b(2 * kPage + 1, 9); w.write_at(&b[1], 2 * kPage, 8 * kPage); w.write_at(&b[1], kPage, kPage);
        Buffer got(kPage); r.read_at(got.p, kPage, kPage); bool ok = !std::memcmp(got.p, &b[1], kPage); r.read_at(got.p, kPage, 9 * kPage); ok = ok && !std::memcmp(got.p, &b[1], kPage);
        r.read_at(got.p, kPage, 7 * kPage); for (size_t i = 0; i < kPage; i++) ok = ok && !got.p[i]; check(ok, "what has been written is read back, gaps as zeros");
    }
    {
        const std::string next = utf8(dir / fs_path("次.tmp")); { File f; f.create(next); f.write_at("new", 3, 0); }
        auto reader = std::make_unique<File>(); reader->open(path); std::thread away([&] { std::this_thread::sleep_for(std::chrono::milliseconds(200)); reader.reset(); });
        replace_file(next, path); away.join(); File f; f.open(path); char c[3]; f.read_at(c, 3, 0); check(f.size() == 3 && !std::memcmp(c, "new", 3) && !std::filesystem::exists(fs_path(next)), "a file is replaced while somebody reads it");
    }
    {
#ifdef _WIN32
        File f; f.open_rw(path); const uint64_t at = uint64_t(8) << 40;  // so much is free nowhere
#else
        File f; f.open_rw("/dev/full"); const uint64_t at = 0;
#endif
        std::string said; try { f.write_at("x", 1, at); } catch (const std::runtime_error& x) { said = x.what(); } check(said == kDiskFull, "a full disk is said in plain words, without the path"); if (said != kDiskFull) std::printf("     %s\n", said.c_str());
    }
    std::error_code e; std::filesystem::remove_all(dir, e); std::printf(bad ? "%d FAILED\n" : "all passed\n", bad); return bad != 0;
}
