#include "check.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <stdexcept>

#include "chat_format.h"
#include "model.h"

namespace mk {
namespace {
bool can_compute(uint32_t type) { try { choose_format(type); return true; } catch (const std::exception&) { return false; } }
std::string gb(double bytes) { char s[32]; std::snprintf(s, sizeof s, bytes < 0.995e9 ? "%.0fMB" : bytes < 99.5e9 ? "%.1fGB" : "%.0fGB", bytes / (bytes < 0.995e9 ? 1e6 : 1e9)); return s; }
std::string joined(const std::vector<std::string>& v, size_t most, const char* between = "、") {
    std::string s; for (size_t i = 0; i < std::min(most, v.size()); i++) s += (i ? between : "") + v[i];
    return v.size() > most ? s + " ほか" + std::to_string(v.size() - most) + "個" : s;
}
std::string shown(std::string s) {  // names and layouts come from the file: nothing in them may steer the terminal
    for (size_t p = 0; (p = s.find('\n', p)) != std::string::npos; p += 2) s.replace(p, 1, "\\n");
    for (char& c : s) if ((unsigned char)c < 32 || c == 127) c = ' ';
    return s.size() > 200 ? s.substr(0, 200) + "…" : s;
}
std::string pattern(std::string name) {  // tensors that differ only in their layer
    if (name.rfind("blk.", 0) == 0) name = "blk.N" + name.substr(std::min(name.size(), name.find('.', 4)));
    return name;
}
bool other_kind(const std::string& arch) {  // of model: they do not write text
    static const std::set<std::string> k = {"clip", "mmproj", "bert", "modern-bert", "nomic-bert", "nomic-bert-moe", "neo-bert", "jina-bert-v2", "jina-bert-v3", "eurobert", "t5encoder", "gemma-embedding", "gemma-embedding2", "whisper", "wan", "flux", "sd1", "sdxl", "sd3", "ltxv", "lumina2", "qwen_image",
        "controlvector", "adapter", "imatrix", "dflash", "eagle3", "gemma4-assistant", "wavtokenizer-dec", "parakeet"};
    return k.count(arch) != 0;
}
}  // namespace

Json check_model(const std::vector<std::string>& files, uint64_t ram) {
    Json r = Json::object(), problems = Json::array(); const auto problem = [&](const char* kind, const std::string& what) { problems.a.push_back(Json::object({{"kind", kind}, {"what", what}})); };
    const auto done = [&] { r.set("problems", problems); return r; };
    std::unique_ptr<Gguf> g; try { g = std::make_unique<Gguf>(gguf_parts(files)); } catch (const std::exception& e) { problem("file", "ファイルを読めません: " + shown(e.what())); return done(); }
    const auto text = [&](const char* k) { auto i = g->kv.find(k); return i == g->kv.end() ? std::string() : shown(i->second.s); };
    const std::string arch = text("general.architecture"); r.set("architecture", arch); r.set("name", text("general.name"));

    // What it consists of.
    double weights = 0, bytes = 0; std::map<std::string, std::pair<int, double>> types; std::map<std::string, int> unknown;
    for (auto& [name, t] : g->tensors) {
        weights += double(t.ne[0]) * t.rows(); bytes += t.bytes(); auto& y = types[gtype_name(t.type)]; y.first++; y.second += t.bytes();
        if (!can_compute(t.type)) { unknown[gtype_name(t.type)]++; t.type = G_BF16; }  // so that the rest can still be looked at
    }
    Json kinds = Json::object(); for (auto& [n, x] : types) kinds.set(n, Json::object({{"tensors", x.first}, {"bytes", x.second}}));
    r.set("weights", weights); r.set("bytes", bytes); r.set("types", kinds);
    if (other_kind(arch)) { problem("architecture", "文章を書くモデルではありません(" + arch + ")。モデル本体のファイルを選んでください。"); return done(); }
    const auto& archs = known_architectures(); const bool known = std::find(archs.begin(), archs.end(), arch) != archs.end();
    if (!known) problem("architecture", "この種類のモデル(" + arch + ")の計算には、まだ対応していません。");
    for (auto& [n, count] : unknown) problem("weights", "重みの形式" + n + "には、まだ対応していません(" + std::to_string(count) + "個の行列)。別の形式のファイルを選んでください。");

    auto d = std::make_shared<PackDir>();
    try { *d = plan_pack(*g); } catch (const std::exception& e) { problem("structure", "ファイルに必要な情報がないか、値が正しくありません: " + shown(e.what())); return done(); }
    r.set("context", d->i("context_length", 0)); r.set("layers", d->i("layers")); r.set("experts", d->i("expert_count", 0)); r.set("experts_used", d->i("expert_used_count", 0));
    std::set<std::string> held; for (auto& m : d->mats) held.insert(m.first); for (auto& v : d->vecs) held.insert(v.first);

    // How it reads and writes text.
    try {
        Tokenizer t; t.init(*d); r.set("tokens", t.size()); r.set("splitting", shown(d->text("tokenizer") + "/" + d->text("splitting")));
        const ChatFormat f = ChatFormat::of(*d, t);
        r.set("question", shown(f.user_a + "…" + f.user_b + f.reply_a)); r.set("thinking", f.thinking == ChatFormat::NEVER ? "no" : f.thinking == ChatFormat::SWITCH ? "switch" : "levels"); r.set("functions", f.list_at != ChatFormat::NOWHERE);
        Json stops = Json::array(); for (auto& s : f.stops) stops.a.push_back(s); r.set("stops", stops);
        for (const std::string* s : {&f.begin, &f.user_a, &f.user_b, &f.reply_a, &f.reply_b}) {  // marks that the model does not have would be read as plain text
            ChatWriter w(t); w.layout(*s); if (s->find("<|") != std::string::npos && w.tokens.empty()) { problem("template", "会話の書式に使う印「" + shown(*s) + "」が、モデルの語彙にありません。"); break; }
        }
        if (d->text("chat_template").empty()) r.set("note", "会話の書式がファイルに書かれていません。会話用ではないモデルかもしれません。");
        else if (f.user_a == "User: " && d->text("chat_template").find("User: ") == std::string::npos) problem("template", "会話の書式が、知っているどれとも違います。");
    } catch (const std::exception& e) { problem("tokenizer", "文章をトークンに分ける規則に、まだ対応していません: " + shown(e.what())); d->texts["tokenizer"] = "llama"; d->token_types.clear(); }  // a kind that takes any vocabulary, so that the rest can still be looked at
    if (!known) return done();

    // What the computation needs: the model is opened with weights that are all zero.
    const auto open = [&](uint64_t budget, int64_t context, bool draft = true) { Options o; o.hollow = d; o.draft = draft; o.threads = 1; o.ram = budget; o.context = context; return open_model(o); };
    double once = 0; int64_t least = 0; const int layers = (int)d->i("layers"), used = (int)d->i("expert_used_count", 0);
    for (auto& [n, m] : d->mats) if (n.rfind("blk.", 0) != 0 || std::atoi(n.c_str() + 4) < layers) once += m.bytes;
    double experts = 0, of_experts = 0; for (size_t l = 0; l < d->experts.size(); l++) if (d->experts[l].part[0].nc) { of_experts += double(d->expert_size((int)l)) * d->i("expert_count"); if ((int)l < layers) experts += double(d->expert_size((int)l)) * used; }
    double disk = double(d->embed.rows * d->embed.row_bytes) + of_experts; for (auto& m : d->mats) disk += m.second.bytes; for (auto& v : d->vecs) disk += v.second.n * 4;
    if (const GTensor* t = g->find("per_layer_token_embd.weight"); t && d->ngram.rows) disk += d->ngram_file.empty() ? double(t->bytes()) : double(g->files[t->file]->size());  // the whole file is read where it is
    r.set("disk", disk); r.set("bytes_always", once); r.set("bytes_experts", experts);
    try {
        const auto m = open(uint64_t(1) << 50, 4096); least = (int64_t)m->need().least;
        try { const uint64_t few = open(uint64_t(1) << 50, 4096, false)->need().least; open(few, 4096); least = (int64_t)few; } catch (const std::exception&) {}  // some do without guesses when RAM is short
        r.set("ram_least", least); r.set("ram_whole", (int64_t)m->need().whole);
        std::vector<std::string> left; for (auto& n : held) if (!m->ws->asked(n) && n.rfind("rope_factors_", 0) != 0) left.push_back(shown(pattern(n)));
        for (auto& [n, t] : g->tensors) if (!held.count(n) && n != "token_embd.weight" && n != "per_layer_token_embd.weight" && n.rfind("rope_factors_", 0) != 0 && (n.rfind("blk.", 0) != 0 || std::atoi(n.c_str() + 4) < layers) && n.find(".ffn_gate_up_exps.weight") == std::string::npos && !std::count_if(std::begin(kExpertParts), std::end(kExpertParts), [&](const char* p) { return n.find(std::string(".") + p + ".weight") != std::string::npos; })) left.push_back(shown(pattern(n)));
        std::sort(left.begin(), left.end()); left.erase(std::unique(left.begin(), left.end()), left.end());
        if (!left.empty()) problem("tensors", "使い方の分からない部分があり、そのまま動かすと正しい答えになりません: " + joined(left, 6));
    } catch (const std::exception& e) { problem("structure", "この種類には対応していますが、このモデルの形にはまだ対応していません: " + shown(e.what())); return done(); }

    if (!ram) ram = std::min<uint64_t>(total_ram_bytes() * 6 / 10, uint64_t(18) << 30);
    r.set("ram", (int64_t)ram);
    if (ram >= (uint64_t)least) try {
        const auto m = open(ram, 0); r.set("capacity", m->opt.context); r.set("bytes_streamed", (int64_t)m->ws->streamed_bytes()); r.set("experts_held", m->ws->slots());
    } catch (const std::exception& e) { problem("ram", shown(e.what())); }
    return done();
}

std::string describe(const Json& r) {
    std::string s; const auto line = [&](const std::string& what, const std::string& is) { s += what + ": " + is + "\n"; }; const auto n = [&](const char* k) { return r.num(k); };
    const auto many = [](double x) { char b[32]; std::snprintf(b, sizeof b, x < 1e9 ? "%.0f万" : "%.1f億", x / (x < 1e9 ? 1e4 : 1e8)); return std::string(b); };
    if (!r.str("architecture").empty()) line("モデル", (r.str("name").empty() ? "(名前なし)" : r.str("name")) + "(" + r.str("architecture") + ")");
    if (const Json* t = r.find("types")) {
        std::vector<std::pair<double, std::string>> v; for (auto& [k, x] : t->o) v.push_back({-x.num("bytes"), k}); std::sort(v.begin(), v.end()); std::vector<std::string> names; for (auto& x : v) names.push_back(x.second);
        line("大きさ", many(n("weights")) + "個の重み、" + gb(n("bytes")) + "(形式: " + joined(names, 5) + ")");
    }
    if (n("experts") > 0) line("専門家", std::to_string((int)n("experts")) + "人のうち、1トークンに" + std::to_string((int)n("experts_used")) + "人を使います");
    if (n("context") > 0) line("学習時の長さ", std::to_string((int64_t)n("context")) + "トークン");
    if (r.find("thinking")) { const std::string t = r.str("thinking"); line("考えてから答える", t == "no" ? "できません" : t == "switch" ? "できます(切り替え式)" : "できます(強さを選べます)"); line("関数の呼び出し", r.find("functions")->b ? "できます" : "書式がないので、ネット検索は別の方法で行います"); }
    if (n("disk") > 0) line("必要なディスク", "変換後 約" + gb(n("disk")) + "(変換中は元のファイルの分も)");
    if (n("ram_least") > 0) line("必要なRAM", "最低 約" + gb(std::ceil(n("ram_least") / 1e8) * 1e8) + "。約" + gb(n("ram_whole")) + "あれば、書いている間はSSDを読みません");
    if (n("ram_least") > n("ram") && n("ram") > 0) line("注意", "上限" + gb(n("ram")) + "では動きません。--ram " + std::to_string((int)std::ceil(n("ram_least") / 1e9)) + " 以上が必要です");
    if (n("ram_least") > 0 && n("ram_least") <= n("ram")) line("1トークンに読む量", gb(n("bytes_always") + n("bytes_experts")) + "(上限" + gb(n("ram")) + "のとき、そのうち毎回SSDから読むのは" + gb(n("bytes_streamed")) + (n("experts") > 0 ? "と、RAMにない専門家)" : ")"));
    if (!r.str("note").empty()) line("注意", r.str("note"));
    const auto& p = r.find("problems")->a; s += "\n" + std::string(p.empty() ? "このモデルは使えます。" : "このモデルは、まだ使えません。") + "\n"; for (auto& x : p) s += "- " + x.str("what") + "\n";
    return s;
}

}  // namespace mk
