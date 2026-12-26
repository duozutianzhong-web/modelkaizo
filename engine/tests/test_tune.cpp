// Choosing threads and reads, and what is kept of it.
#include <cstdio>
#include <fstream>
#include <numeric>

#include "tune.h"

using namespace mk;

int main() {
    int bad = 0; auto check = [&](const char* what, bool ok) { std::printf("%-4s %s\n", ok ? "ok" : "BAD", what); bad += !ok; };
    check("the fastest", choose_threads({{2, {10, 20}, 0}, {4, {7, 12}, 0}, {8, {9, 15}, 0}}) == 4);
    check("one less if it costs little", choose_threads({{3, {7.1, 12.1}, 0}, {4, {7, 12}, 0}}) == 3 && choose_threads({{3, {7.4, 12.5}, 0}, {4, {7, 12}, 0}}) == 4);
    check("short passes count as much as long ones", choose_threads({{2, {5, 100}, 0}, {6, {10, 90}, 0}}) == 2);
    check("nothing measured", choose_threads({}) == 0 && choose_reads({}) == 8);
    check("the fewest reads that are fast", choose_reads({{1, 500}, {2, 900}, {4, 1500}, {8, 2950}, {16, 3000}}) == 8 && choose_reads({{1, 500}, {2, 500}, {4, 490}, {8, 480}, {16, 470}}) == 4);

    const std::string dir = utf8(std::filesystem::temp_directory_path() / fs_path("mk 調整 " + std::to_string(uint64_t(now_s() * 1e6)))), model = dir + "/x.mkp"; std::filesystem::create_directories(fs_path(dir));
    Tuning t; t.threads = 1; t.io_threads = 4; auto same = [&](const std::string& key) { const Tuning k = kept_tuning(model, key); return k.threads == 1 && k.io_threads == 4; };
    check("nothing kept yet", !same("a b"));
    check("kept", keep_tuning(model, "a b", t) && same("a b"));
    check("not for another computer", !same("a c") && !same("a") && !same("a b "));
    auto refuses = [&](const std::string& text) { std::ofstream(fs_path(model + ".tune")) << text; return !kept_tuning(model, "a b").threads; };
    check("damaged", refuses("") && refuses("a b") && refuses("a b\n") && refuses("a b\n1") && refuses("a b\n0 4") && refuses("a b\n100000 4") && refuses("a b\n1 -1") && refuses("a b\n1 99999999999999999999") && refuses(std::string(100, '\0')));
    check("no place to keep it", !keep_tuning(dir + "/none/x.mkp", "a b", t)); std::filesystem::remove_all(fs_path(dir));

    ThreadPool pool(2); bool right = true;
    for (int n : {3, 1, 4, 4, 2, 0, 5}) { pool.resize(n); for (int k = 0; k < 200; k++) { std::vector<int> v(97); pool.spread(97, 3, [&](int a, int e, int) { for (int i = a; i < e; i++) v[i]++; }); right = right && std::accumulate(v.begin(), v.end(), 0) == 97; } right = right && pool.size() == std::max(1, n); }
    check("another number of threads", right);
    std::printf(bad ? "%d failed\n" : "all passed\n", bad); return bad != 0;
}
