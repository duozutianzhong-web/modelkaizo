#include "graphics.h"

#include <algorithm>
#include <cstdio>

#include "gpu.h"
#include "json.h"
#include "platform.h"

namespace mk::graphics {

std::string in_words(const std::string& why) {
    const auto has = [&](const char* s) { return why.find(s) != std::string::npos; };
    if (has("RAMの上限")) return "メモリの上限が足りません。GPUを使うには、少し多く要ります。";
    if (has("memory is full")) return "GPUの空きメモリが足りません。";
    if (has("memory of its own")) return "専用のメモリを持つGPUが見つかりません。";
    if (has("cannot compute")) return "このGPUでは計算できません。";
    if (has("river") || has("Vulkan")) return "GPUのドライバーが見つからないか、古いものです。GPUのメーカーのサイトから新しいドライバーを入れると、使えることがあります。";
    return "GPUでエラーが起きました。";
}
int print_cards() {
    std::string why; const auto all = Gpu::list(why); Json l = Json::array(); for (auto& c : all) l.a.push_back(Json::object({{"name", c.name}, {"kind", c.kind}, {"memory", double(c.memory)}, {"free", double(c.free)}}));
    std::printf("%s\n", Json::object({{"cards", l}, {"why", why}}).dump().c_str()); return 0;
}
bool look(int number, Card& card, std::string& why) try {
    const double until = now_s() + 15; std::string said; const int code = run_program({program_file(), "cards"}, "", said, [&] { return now_s() > until; });
#ifdef _WIN32
    const char* const broken = "GPUのドライバーが正しく動いていません。GPUのメーカーのサイトから新しいドライバーを入れると、使えることがあります。";
#else  // our program there is static, and such a one can load a driver only where the C library is nearly the one it was built with
    const char* const broken = "GPUを調べられませんでした。Linuxでは、この版がGPUを使えるのはUbuntu 24.04やDebian 13などだけです。そのどれかなら、GPUのドライバーを新しくすると使えることがあります。";
#endif
    if (code) { std::fprintf(stderr, "modelkaizo cards: %d\n", code); why = broken; return false; }
    const Json j = Json::parse(said.substr(std::min(said.find('{'), said.size()))); const Json* l = j.find("cards"); if (!l || l->a.empty()) { why = in_words(j.str("why") + " Vulkan"); return false; }
    const Json* best = nullptr; bool shares = false; for (auto& x : l->a) { const int kind = (int)x.num("kind"); shares |= kind == 1; if (number >= 0 ? &x - l->a.data() == number : kind == 2 && (!best || x.num("free") > best->num("free"))) best = &x; }
    if (!best) { why = shares ? "このPCのGPUは、CPUに入っているものです。専用のメモリを持つGPUだけを使えます。" : "GPUのドライバーが見つかりません。GPUがあるPCなら、メーカーのサイトからドライバーを入れると使えます。"; return false; }  // the last: only a program that acts as a card
    card = {best->str("name"), best->num("memory") / 1e9, best->num("free") / 1e9}; char b[96]; std::snprintf(b, sizeof b, "GPUの空きメモリが足りません(空き%.1fGB)。", card.free);
    if (card.free * 0.8 < kLeast) { why = card.name + ": " + b; return false; }
    return true;
} catch (const std::exception& e) { std::fprintf(stderr, "modelkaizo cards: %s\n", e.what()); why = "GPUを調べられませんでした。"; return false; }

}  // namespace mk::graphics
