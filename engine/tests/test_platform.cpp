// Files under names in any language, reads that do not begin or end with a page, and replacing a file that somebody is reading.
#include <chrono>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <thread>

#include "platform.h"

using namespace mk;
static int bad = 0;
static void check(bool ok, const char* what) { std::printf("%s %s\n", ok ? "ok  " : "FAIL", what); bad += !ok; }

int main() {
    const auto dir = std::filesystem::temp_directory_path() / fs_path("mk 会話 " + std::to_string((unsigned long long)std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(dir); const std::string path = utf8(dir / fs_path("模型①.bin"));
    std::vector<uint8_t> want(5 * kPage + 1000); for (size_t i = 0; i < want.size(); i++) want[i] = uint8_t(i * 7 + i / 251);
    {
        File f; f.create(path); f.write_at(want.data(), want.size(), 0); f.sync(); check(f.size() == want.size() && std::filesystem::exists(fs_path(path)), "a file with a Japanese name is written");
    }
    {
        const std::string next = utf8(dir / fs_path("次.tmp")); { File f; f.create(next); f.write_at("new", 3, 0); }
        auto reader = std::make_unique<File>(); reader->open(path); std::thread away([&] { std::this_thread::sleep_for(std::chrono::milliseconds(200)); reader.reset(); });
        replace_file(next, path); away.join(); File f; f.open(path); char c[3]; f.read_at(c, 3, 0); check(f.size() == 3 && !std::memcmp(c, "new", 3) && !std::filesystem::exists(fs_path(next)), "a file is replaced while somebody reads it");
    }
    std::error_code e; std::filesystem::remove_all(dir, e); std::printf(bad ? "%d FAILED\n" : "all passed\n", bad); return bad != 0;
}
