// What `modelkaizo bench` without a model calculates, and that it leaves nothing on the disk.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <set>

#include "bench_pc.h"
#include "offers.h"

using namespace mk;

int main() {
    int bad = 0; auto check = [&](const char* what, bool ok) { std::printf("%-4s %s\n", ok ? "ok" : "BAD", what); bad += !ok; };
    const struct { double ram, ssd, work, text, code; } known[] = {{50.6, 0.55, 7, 5.7, 4.4}, {50.6, 6.5, 7, 21.4, 24.8}, {88.2, 13, 3.7, 37.9, 45.1}, {127.1, 6, 3, 37.2, 36.0}};  // with every single read of a recording followed through
    for (auto& k : known) for (bool code : {false, true}) {
        const Expected e = expected_speed(code, k.ram, k.ssd, k.work), more[] = {expected_speed(code, k.ram * 1.2, k.ssd, k.work), expected_speed(code, k.ram, k.ssd * 1.2, k.work), expected_speed(code, k.ram, k.ssd, k.work / 1.2)};
        check("the speed that was calculated with a recording", std::fabs(e.speed / (code ? k.code : k.text) - 1) < 0.04 && e.kept >= 1 && e.computed >= e.kept);
        for (auto& m : more) check("a better computer is not slower", m.speed >= e.speed);
    }

    // How any model would run: 0.8 GB as measured, then what people ask for with 8 GB of RAM
    { const auto small = [](double ram) { return fit_of(806e6, 1e9, "gemma-3-1b-it-Q4_K_M", "gemma3", {ram, ram, 0, 3.5e9, 63e9}); }; const auto near = [](double is, double was) { return is > was / 1.5 && is < was * 1.5; };
      check("a small model fits, and is as fast as it was", small(1.6e9).fits == "yes" && small(1.6e9).why.empty() && near(small(1.6e9).pace, 36)); check("with less RAM it reads the disk, and is as slow as it was", small(1.0e9).fits == "slow" && !small(1.0e9).why.empty() && near(small(1.0e9).pace, 7.6) && near(small(1.2e9).pace, 11.4));
      const Pc pc{4.8e9, 6e9, 0, 2e9, 30e9}; const Fit dense = fit_of(18e9, 31e9, "gemma-4-31B-it-Q4_K_M", "gemma4", pc), experts = fit_of(10e9, 25.2e9, "gemma-4-26B-A4B-it-UD-IQ2_M", "gemma4", pc), huge = fit_of(700e9, 1e12, "Riese-1000B-A32B", "deepseek2", pc), card = fit_of(18e9, 31e9, "gemma-4-31B-it-Q4_K_M", "gemma4", {4.8e9, 6e9, 25e9, 2e9, 30e9});
      check("a large one without experts is told to be slow", dense.fits == "slow" && dense.pace > 0 && dense.pace < 0.3 && dense.why.find("設定") == std::string::npos && !card.why.size() && card.fits == "yes"); check("with experts it is much faster", experts.pace > 10 * dense.pace); check("and one that cannot be held at all is none", huge.fits == "no" && !huge.why.empty());
      const Fit more = fit_of(4e9, 7e9, "x-7B", "llama", pc); check("more RAM is recommended where it helps", more.fits == "slow" && more.why.find("6GB") != std::string::npos);
      check("without a measurement no speed is told", !fit_of(18e9, 31e9, "x", "llama", {4.8e9, 6e9}).pace && !fit_of(1e9, 2e9, "x", "llama", {4.8e9, 6e9}).pace); bool mixed; check("a part of the weights that is not known", used_share("x", "qwen3moe", 1e9, mixed) == 0 && mixed && fit_of(10e9, 2e10, "x", "qwen3moe", pc).pace == 0);
      const Fit inner = fit_of(4.7e9, 7.5e9, "gemma-4-E4B-it-Q4_K_M", "gemma4", pc); const Pc here{5e9, 13e9, 0, 3.5e9, 93e9}; const auto about = [&](double bytes, double weights, const char* name, double was) { const double is = fit_of(bytes, weights, name, "gemma4", here).pace; return is > was * 0.9 && is < was * 1.1; };
      check("Gemma 4 is as fast as its answers were", about(5154941280., 7.5e9, "gemma-4-E4B_q4_0-it", 22) && about(3349516256., 5e9, "gemma-4-E2B_q4_0-it", 31) && about(4977171584., 7.5e9, "gemma-4-E4B-it-Q4_K_M", 13) && about(14439363584., 25.2e9, "gemma-4-26B_q4_0-it Gemma 4 26B-A4B", 10.8) && about(5302272352., 7.5e9, "Huihui-gemma-4-E4B-it-qat-q4_0-unquantized-abliterated-Q4_K Gemma 4 E4B 無検閲版", 18));
      const auto waits = [](double bytes, double weights, const char* name, Pc p) { return fit_of(bytes, weights, name, "gemma4", p).waits; }; const auto b31 = [&](Pc p) { return waits(17651001568., 30.7e9, "gemma-4-31B_q4_0-it Gemma 4 31B", p); }; const auto b26 = [&](Pc p) { return waits(14439363584., 25.2e9, "gemma-4-26B_q4_0-it Gemma 4 26B-A4B", p); };
      check("minutes until the first answer: by the limit that is set, not by the RAM of the PC; before anything was measured, too", b31({5e9, 25e9, 0, 3.5e9, 60e9}) && b31({5e9, 6e9, 0, 0, 0}) && !b31({25e9, 25e9, 0, 3.5e9, 60e9}));
      check("not with a card that holds it, and not for the smaller ones", !b31({5e9, 6e9, 23.5e9, 3.5e9, 40e9}) && !b26({5e9, 6e9, 0, 3.5e9, 40e9}) && !b26({5e9, 6e9, 0, 0, 0}) && !waits(5154941280., 7.5e9, "gemma-4-E4B_q4_0-it", {5e9, 6e9, 0, 0, 0}));
      const auto oss = [](double ram) { return fit_of(12109566624., 21e9, "gpt-oss-20b-MXFP4 gpt-oss-20b", "gpt-oss", {ram, 13e9, 0, 3.5e9, 93e9}).pace; }; check("gpt-oss with little RAM is as slow as it was", oss(5e9) > 6.3 && oss(5e9) < 7.8 && oss(13e9) > 15 && oss(13e9) < 18.5);
      const auto twelve = [](Pc p) { return fit_of(6975879296., 12e9, "gemma-4-12b-it-qat-q4_0 Gemma 4 12B", "gemma4", p); }; const Fit little = twelve({5e9, 13e9, 0, 4.8e9, 93e9}), enough = twelve({12e9, 13e9, 0, 4.8e9, 93e9});
      check("and of the 12B it says that 5 GB are too few", little.fits == "slow" && little.pace > 1.1 && little.pace < 1.4 && enough.fits == "yes" && enough.pace > 8 && enough.pace < 10.5);
      const auto big = [](Pc p) { return fit_of(17651001568., 30.7e9, "gemma-4-31B_q4_0-it Gemma 4 31B", "gemma4", p); }; const Fit eight = big({4.8e9, 6e9, 0, 0, 0}), much = big({5e9, 25e9, 0, 3.5e9, 60e9}), full = big({25e9, 25e9, 0, 3.5e9, 60e9});
      check("the 31B is very slow without 23 GB, said before anything was measured, too", eight.fits == "slow" && eight.why.find("17GB") != eight.why.npos && much.why.find("23GBにすると") != much.why.npos && much.pace < 0.3 && full.fits == "yes" && full.pace < 3);
      check("a table that stays on the disk needs no RAM", inner.fits == "yes" && inner.ram < 4e9); }

    {   // The shelf: every entry can be loaded and checked, and its progress is reckoned with a size that is one
        std::set<std::string> ids, titles; bool whole = true, sizes = true;
        for (auto& o : shelf()) {
            const Source& s = o.source; whole = whole && ids.insert(o.id).second && titles.insert(o.title).second && !s.repo.empty() && s.commit.size() == 40 && !s.licence.empty() && !o.what.empty() && (!s.guess.size || (s.guess.sha256.size() == 64 && s.guess_commit.size() == 40));
            for (auto& f : s.files) whole = whole && f.size && f.sha256.size() == 64;
            sizes = sizes && s.packed > s.bytes() / 2 && s.packed <= s.bytes() * 3 / 2;
        }
        check("the shelf is complete", whole && ids.count("gemma-4-31B-it-UD-IQ3_XXS") && ids.count("gemma-4-31B_q4_0-it")); check("and knows the sizes of its models", sizes);
        const auto light = [](Pc p) { return fit_of(11837782976., 30.7e9, "gemma-4-31B-it-UD-IQ3_XXS Gemma 4 31B 軽量版", "gemma4", p); }; const auto board = [&](double free) { return light({5e9, 13e9, free * 0.8 - 0.5e9, 3.5e9, 40e9}); }; const Fit none = light({5e9, 13e9, 0, 3.5e9, 40e9});
        const auto reads = [&](double ram, const char* gb) { return light({ram, 13e9, 0, 3.5e9, 40e9}).why.find(std::string("SSDから約") + gb) != std::string::npos; }; check("it reads as much for a token as the engine did", reads(5e9, "11GB") && reads(8e9, "7.7GB") && reads(12e9, "3.7GB"));
        check("the 31B in 3 bits fits with a card of 24 GB and a limit of 5 GB, and with none of 8, 12 or 16, as its line says; without a card it is very slow", board(23e9).fits == "yes" && board(15e9).fits == "slow" && board(11e9).fits == "slow" && board(7e9).fits == "slow" && none.fits == "slow" && none.waits);
        const auto with = [&](double spare, bool keeps) { return light({5e9, 24e9, 0, 3.5e9, 40e9, spare, keeps}); }; const Fit off = with(13e9, false), on = with(13e9, true), few = with(5e9, true), none_free = with(0, true); const auto says = [](const Fit& f, const char* x) { return f.why.find(x) != f.why.npos; };
        check("with its file in free memory it is faster, and says from where it reads", on.fits == "slow" && on.pace > 2 * off.pace && says(on, "控えから") && !says(on, "SSD")); check("the switch is named where it helps, and only there", says(off, "控えを置く") && off.pace == none.pace && !says(none, "控え") && !says(on, "オン"));
        check("with less free memory a part comes from the disk", few.pace > none.pace && few.pace < on.pace && says(few, "SSDから約6.2GB") && !says(few, "控え") && none_free.pace == none.pace);
        const auto moe = [&](double spare, bool keeps) { return fit_of(62.3e9, 35e9, "Qwen4-35B-A3B", "qwen4exp", {5e9, 24e9, 0, 3.5e9, 40e9, spare, keeps}); }; check("the same with experts", moe(70e9, true).pace > moe(70e9, false).pace && says(moe(70e9, false), "控えを置く") && moe(30e9, true).pace > moe(0, true).pace && moe(30e9, true).pace < moe(70e9, true).pace && moe(0, true).pace == moe(0, false).pace);
    }
    const std::string dir = utf8(std::filesystem::temp_directory_path() / fs_path("mk 計測 " + std::to_string(uint64_t(now_s() * 1e6)))); std::filesystem::create_directories(fs_path(dir)); auto empty = [&] { return std::filesystem::is_empty(fs_path(dir)); };
    { File f; f.create_temporary(dir); Buffer a(8 * kPage), b(8 * kPage); for (size_t i = 0; i < a.n; i++) a.p[i] = uint8_t(i * 7 + i / 256); f.write_at(a.p, a.n, 0); f.write_at(a.p, a.n, a.n); f.sync(); f.read_at(b.p, b.n, b.n);
      check("a temporary file", f.size() == 2 * a.n && !std::memcmp(a.p, b.p, a.n)); f.close(); check("it is gone when it is closed", empty()); }
    bench_pc(dir, 100000000); check("the measurement leaves nothing behind", empty()); std::filesystem::remove_all(fs_path(dir));
    bool refused = false; try { bench_pc(dir, 100000000); } catch (const std::exception& e) { refused = std::string(e.what()).find(dir) == std::string::npos; } check("no such folder", refused);
    std::printf(bad ? "%d failed\n" : "all passed\n", bad); return bad != 0;
}
