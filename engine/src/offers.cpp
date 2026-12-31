#include "offers.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <regex>
#include <stdexcept>

#include "chat_format.h"
#include "platform.h"

namespace mk {
namespace {
std::string file_title(const std::string& title, const std::string& name) {  // with the kind of its numbers, by which people tell the files of a page apart
    static const std::regex kind("(^|[-_.])((UD-)?(I?Q[1-8](_[A-Z0-9]+)*|T?Q[12]_0|BF16|F16|F32))$", std::regex::icase); std::smatch m;
    return std::regex_search(name, m, kind) && title.find(m[2].str()) == std::string::npos ? title + " (" + m[2].str() + ")" : title;
}
const char* const kFree = "質問を断りにくくしたモデルです。危険な内容や誤った内容でも答えることがあります。";
std::string gb(double bytes) { char b[32]; std::snprintf(b, sizeof b, bytes < 9.95e9 ? "%.1fGB" : "%.0fGB", bytes / 1e9); return b; }
}  // namespace

Json Offer::kept() const {
    Json files = Json::array(); for (auto& f : source.files) files.a.push_back(Json::object({{"path", f.path}, {"size", double(f.size)}, {"sha256", f.sha256}}));
    Json j = Json::object({{"id", id}, {"repo", source.repo}, {"commit", source.commit}, {"licence", source.licence}, {"files", files}, {"title", title}, {"maker", maker}, {"family", family}, {"thinks", thinks}, {"note", note}, {"weights", weights}, {"sees", sees}});
    if (const Remote& g = source.guess; g.size) j.set("guess", Json::object({{"repo", source.guess_repo}, {"commit", source.guess_commit}, {"path", g.path}, {"size", double(g.size)}, {"sha256", g.sha256}})); return j;
}
Offer Offer::of(const Json& j) {
    Offer o; o.id = j.str("id"); o.source.repo = j.str("repo"); o.source.commit = j.str("commit"); o.source.licence = j.str("licence"); o.title = j.str("title"); o.maker = j.str("maker"); o.family = j.str("family"); o.thinks = j.str("thinks"); o.note = j.str("note"); o.weights = j.num("weights"); if (const Json* x = j.find("sees")) o.sees = x->b;
    if (const Json* g = j.find("guess")) { const double n = g->num("size"); if (!(n >= 1 && n < 1e12) || g->str("sha256").size() != 64) throw std::runtime_error("a file for guesses in the settings has no size or no checksum"); o.source.guess = {g->str("path"), (uint64_t)n, g->str("sha256")}; o.source.guess_repo = g->str("repo"); o.source.guess_commit = g->str("commit"); }
    if (const Json* f = j.find("files")) for (auto& x : f->a) { const double n = x.num("size"); if (!(n >= 1 && n < 1e15) || x.str("sha256").size() != 64) throw std::runtime_error("a model in the settings has no size or no checksum"); o.source.files.push_back({x.str("path"), (uint64_t)n, x.str("sha256")}); }
    if (o.source.files.empty() || o.source.repo.empty() || o.source.commit.empty() || o.id != o.source.name()) throw std::runtime_error("a model in the settings is not complete"); o.source.packed = o.source.bytes() * 3 / 2; return o;
}
Offer offer_of(const HubPage& p, const Source& s) {
    Offer o; o.source = s; o.id = s.name(); o.title = file_title(p.title(), o.id); o.maker = p.maker(); o.family = p.family; o.weights = p.weights; o.sees = p.family == "qwen4exp" && o.id.starts_with("Qwen4-35B-A3B");  // for these we have the file with which they see
    static const std::regex free("uncensored|abliterat|heretic|obliterat|unfiltered|decensored|disinhibit|jailbr[eo]", std::regex::icase); if (std::regex_search(p.repo, free) || std::regex_search(o.id, free)) o.note = kFree;
    if (!p.layout.empty()) try { const auto t = ChatFormat::detect(p.family, p.layout, p.begins, p.ends, false).thinking; o.thinks = t == ChatFormat::NEVER ? "never" : t == ChatFormat::ALWAYS ? "always" : "can"; } catch (const std::exception&) {}  // a layout that we do not know: nothing is said
    return o;
}
const std::vector<Offer>& shelf() {
    static const std::vector<Offer> all = [] {
        std::vector<Offer> r;
        if (!kQwen4.files.empty()) r.push_back({"small", kQwen4, "Qwen4 35B-A3B 無検閲版 軽量版", "SC117", "標準のモデル。日本語の文章、物語、相談に向き、画像も見られます。", "qwen4exp", "can", kFree, 35e9, true});
        if (!kQwen8.files.empty()) r.push_back({"large", kQwen8, "Qwen4 35B-A3B 無検閲版 8ビット版", "SC117", "標準のモデルの、より正確な版。そのぶん遅く、場所も多く使います。", "qwen4exp", "can", kFree, 35e9, true});
        const auto add = [&](const char* title, const char* maker, const char* what, const char* family, const char* thinks, double weights, Source s) { const std::string id = s.name(); if (!s.packed) s.packed = s.bytes() * 3 / 2; r.push_back({id, std::move(s), title, maker, what, family, thinks, "", weights, false}); };
        if (!kQwen8.files.empty()) { Source s; s.repo = kQwen8.repo; s.commit = kQwen8.commit; s.licence = kQwen8.licence; s.eyes = kQwen8.eyes; s.table = 1; s.packed = 28074480316; s.files = {
              {"UD-Q5_K_XL/Qwen4-35B-A3B-abliterated-UD-Q5_K_XL-00001-of-00002.gguf", 27838636640, "2b7f55d6115eb64d3fefa73ff98a590feb1f52ea37ca2d0fb2fd1c43028e91f5"},
              {"UD-Q5_K_XL/Qwen4-35B-A3B-abliterated-UD-Q5_K_XL-00002-of-00002.gguf", 15360344256, "936673997e4764f046df6db5b59875c26b2b7cd0dfeb4e369458b02bb9c2f25e"}};
          add("Qwen4 35B-A3B 無検閲版 6ビット版", "SC117", "標準のモデルの、8ビット版に近い正確さで、より速い版。固定の部分はほぼ8ビット、専門家は約6ビットです。8ビット版との差は測定の誤差の範囲でした(次の言葉が当たった割合は7,648か所で62.7%と63.0%)。速さは、グラフィックボードなしで8ビット版の1.1倍から1.4倍ほどです(4コアで測定)。グラフィックボードでは、まだ測っていません。ダウンロードは43GB、空き容量は約44GB必要です。", "qwen4exp", "can", 35e9, std::move(s)); r.back().note = kFree; r.back().sees = true; }
        { Source s; s.repo = "google/gemma-4-E4B-it-qat-q4_0-gguf"; s.commit = "4b4a2c1d584be7264f87aac328a1bc739ce81b6c"; s.licence = "apache-2.0"; s.files = {{"gemma-4-E4B_q4_0-it.gguf", 5154941280, "676c35070db6dbe52f93e9c864ee0fba4eddea94b9c875d9cb10daff453fbaee"}};
          s.guess = {"model.safetensors", 159138208, "9d0e2053067590cae9a8f4fcc57eefbe20dff90599360458ebd451e5cb5c947d"}; s.guess_repo = "google/gemma-4-E4B-it-qat-q4_0-unquantized-assistant"; s.guess_commit = "27f8d204f09f2be353d6ff0bf0d012792b13c79f";
          add("Gemma 4 E4B", "Google", "軽くて速いモデル。日本語の質問や文章に、メモリの少ないPCでも答えます。", "gemma4", "can", 7.5e9, std::move(s)); }
        { Source s; s.repo = "google/gemma-4-E2B-it-qat-q4_0-gguf"; s.commit = "675cff42a74c774d6cb76f76d8eacb49b48c9b93"; s.licence = "apache-2.0"; s.files = {{"gemma-4-E2B_q4_0-it.gguf", 3349516256, "fa401b55b07ee70a54c6dae3903c783a6e65064312529ea57175cb5f8dec6634"}};
          s.guess = {"model.safetensors", 157565344, "93682eb1c97639d18f007704dc880bd74cbe530adaf7b1bb561213863fdad2a6"}; s.guess_repo = "google/gemma-4-E2B-it-assistant"; s.guess_commit = "2d874ef7d29f9a30599a1e4b3c1cbc9595f005df";
          add("Gemma 4 E2B", "Google", "いちばん軽いモデル。短い質問や言い換えに向き、知識や長い文章では間違いが増えます。", "gemma4", "can", 5e9, std::move(s)); }
        { Source s; s.repo = "google/gemma-4-26B-A4B-it-qat-q4_0-gguf"; s.commit = "d1c082be9cf3c8a514acf63b8761f4b41935842e"; s.licence = "apache-2.0"; s.files = {{"gemma-4-26B_q4_0-it.gguf", 14439363584, "3eca3b8f6d7baf218a7dd6bba5fb59a56ee25fe2d567b6f5f589b4f697eca51d"}};
          s.guess = {"model.safetensors", 839427840, "006c8713b29b046e296c0f0b7c524aa9264ae07ae8b0c3888b9bc062242297ff"}; s.guess_repo = "google/gemma-4-26B-A4B-it-assistant"; s.guess_commit = "6e5aaaf4c42b98394530b8fda2e95cadd65c151c";
          add("Gemma 4 26B-A4B", "Google", "大きめで正確なモデル。メモリに入りきらない分はSSDから読みながら動きます。", "gemma4", "can", 25.2e9, std::move(s)); }
        { Source s; s.repo = "google/gemma-4-31B-it-qat-q4_0-gguf"; s.commit = "59dde24573e7e61570dba08b18a2e1fe246955ed"; s.licence = "apache-2.0"; s.files = {{"gemma-4-31B_q4_0-it.gguf", 17651001568, "179cfb99212709597eae5929112cfca677e1bbf566178b479ae1da0c4772874b"}};
          s.guess = {"model.safetensors", 939042560, "50008e854554a1a9c26317216cd99ae5a3567d4942c9e061398b995cc48c34b9"}; s.guess_repo = "google/gemma-4-31B-it-qat-q4_0-unquantized-assistant"; s.guess_commit = "96d4c8ca3cb38c107a8478587878124895d1e844";
          add("Gemma 4 31B", "Google", "いちばん大きいGemma 4。24GBのグラフィックボードがあるPC向きです。ないPCでは32GBのメモリがあってもゆっくりで、それより少ないと、1語ごとに17GBすべてを使うため、とても遅くなります。", "gemma4", "can", 30.7e9, std::move(s)); }
        { Source s; s.repo = "unsloth/gemma-4-31B-it-GGUF"; s.commit = "c1ac76e99d5513b141e8adde7288b85c3f9c32ec"; s.licence = "apache-2.0"; s.files = {{"gemma-4-31B-it-UD-IQ3_XXS.gguf", 11837782976, "beb8b6e69da5d3778d781664d376f94962528c84982e1bf5aa7453d9b2d739b8"}}; s.packed = 12480998375;
          s.guess = {"model.safetensors", 939042560, "50008e854554a1a9c26317216cd99ae5a3567d4942c9e061398b995cc48c34b9"}; s.guess_repo = "google/gemma-4-31B-it-qat-q4_0-unquantized-assistant"; s.guess_commit = "96d4c8ca3cb38c107a8478587878124895d1e844";
          add("Gemma 4 31B 軽量版", "Google", "Gemma 4 31Bを約3ビットに縮めた12GBの版(4ビットの版は18GB)。24GBのグラフィックボードがあれば、メモリの上限が5GBのままでも収まる見込みです。それより小さいものでは入りきらないので、設定の「空いているメモリにモデルの控えを置く」をオンにすると速くなります。縮めたぶん、4ビットの版より正確さは落ちます(次に選ぶ言葉が4ビットの版と同じになるのは、約8割)。入れるには、ディスクに約15GBの空きが要ります。", "gemma4", "can", 30.7e9, std::move(s)); }
        { Source s; s.repo = "huihui-ai/Huihui-gemma-4-E4B-it-qat-q4_0-unquantized-abliterated-GGUF"; s.commit = "bc37dec4db35ea0fcad97be7a8c6b3f6a499616b"; s.licence = "apache-2.0"; s.files = {{"Huihui-gemma-4-E4B-it-qat-q4_0-unquantized-abliterated-Q4_K.gguf", 5302272352, "64434f2da081f912729e5c4732def7303eb5244d3fee493b9675bc4e9af52d4c"}};
          s.guess = {"model.safetensors", 159138208, "9d0e2053067590cae9a8f4fcc57eefbe20dff90599360458ebd451e5cb5c947d"}; s.guess_repo = "google/gemma-4-E4B-it-qat-q4_0-unquantized-assistant"; s.guess_commit = "27f8d204f09f2be353d6ff0bf0d012792b13c79f";
          add("Gemma 4 E4B 無検閲版", "huihui-ai", "Gemma 4 E4Bを、答えるのを断りにくくした版。ほかは元のモデルとほぼ同じで、少しだけ遅くなります。", "gemma4", "can", 7.5e9, std::move(s)); }
        return r;
    }(); return all;
}

double used_share(const std::string& name, const std::string& family, double weights, bool& mixed) {
    static const std::regex parts("([0-9.]+)B-A([0-9.]+)B", std::regex::icase), inner("(^|[-_ ])E([0-9.]+)B", std::regex::icase); std::smatch m; mixed = true;  // 26B-A4B; gemma's E4B leaves a table on the disk of which a token needs a line
    if (std::regex_search(name, m, parts)) if (const double all = std::atof(m[1].str().c_str()), on = std::atof(m[2].str().c_str()); all > 0 && on > 0 && on < all) return on / all;
    if (family == "gpt-oss") return weights > 5e10 ? 5.1 / 117 : 3.6 / 21;
    mixed = family.find("moe") != std::string::npos || family == "glm5-next" || family.starts_with("inkling2") || family == "deepseek2" || family == "step35"; if (mixed) return 0;  // so many that it does not say
    if (family.starts_with("gemma") && std::regex_search(name, m, inner) && weights > 0) return std::min(1.0, std::atof(m[2].str().c_str()) * 1e9 / weights);
    return 1;
}
// What does not fit is read again for every token: of a model with 0.8 GB, 0.43 GB with 1.0 GB of RAM and 0.27 GB with 1.2, as measured, and 36 tokens a second became 8 and 11.
// The rest of the RAM goes to the conversation and to what is being computed. With experts, few are needed for a token, and those that come often stay in RAM: measured with the standard model in 5 GB, 5% of what a token
// uses is read with 2 bits, where 23% of the model fits, and 12% with 8 bits, where 10% fits; the tenth power says rather too much than too little. gpt-oss takes 4 of only 32 experts, and they change more: 7 tokens a second in 5 GB, 16.5 in 13.
// What the system keeps of the file in free memory comes at 0.42 of what the RAM gives, as measured on Linux; 0.3 is reckoned with. As many layers as fit there are kept, see WeightStore::from; the rest comes from the disk.
// Without experts a large model needs more besides its weights: 0.127 bytes for each of them in RAM, for the conversation, the pass and the layers that come in turns, and 0.065 on the card. As the engine did it with a file laid out as
// Gemma 4 31B in 3 bits: 10.9, 7.6 and 3.9 GB were read for every token with 5, 8 and 12 GB of RAM, and 5.7, 3.8 and 2.2 with 5 GB and 6, 8 and 10 GB of a card on which no conversation lay.
Fit fit_of(double bytes, double weights, const std::string& name, const std::string& family, const Pc& pc) {
    Fit f; bool mixed = false; const double share = used_share(name, family, weights, mixed), all = mixed ? bytes : bytes * share, own = mixed ? 0 : 0.127 * weights * share, card = mixed ? pc.card : std::max(0.0, pc.card * 0.9 - 0.065 * weights * share), room = std::max(0.0, std::min(pc.ram * 0.8 - 0.4e9, pc.ram - own)) + card;
    const auto needs = [&](double here) { return std::max((here + 0.4e9) / 0.8, here + own); }; f.ram = needs(all);
    static const std::regex plain("q4_0(?!-unquantized)|mxfp4", std::regex::icase), all_k("q4_k([^_]|$)", std::regex::icase); const bool table = !mixed && share < 1, four = std::regex_search(name, plain); const double way = table ? (four ? 1.1 : std::regex_search(name, all_k) ? 0.8 : 0.5) : four ? 0.65 : 0.4, rest = table ? 0.02 : 0;  // way: of what the RAM gives; rest: seconds a token takes besides. Such a table costs time whatever the size: in answers, not in text that repeats, Gemma 4 E4B and E2B in q4_0 wrote 22 and 31 tokens a second, Q4_K of E4B 18, Q4_K_M 13
    const auto more = [&](double need) { char b[8]; std::snprintf(b, sizeof b, "%.0f", std::ceil(std::max(1.0, need / 1e9))); return std::string(b); };
    const double reads = pc.disk > 0 ? pc.disk : 5e9;  // before anything was measured: a fast SSD, so that nobody is warned without need
    const auto kept = [&](double again) { return again > 0 ? std::min(1.0, double(for_files(uint64_t(pc.spare))) / again) : 0; }; const double cached = pc.copies > 0 ? std::max(reads, 0.3 * pc.copies) : 1e10;
    const std::string there = "空いているメモリの控えから読みます。ほかのソフトがそのメモリを使うと、とても遅くなります。", hint = "「設定」の「空いているメモリにモデルの控えを置く」をオンにすると、速くなります。";
    if (mixed) {
        if (bytes * 0.05 > pc.most * 0.8 + pc.card) { f.fits = "no"; f.why = "いつもメモリに置く部分だけで、このPCのメモリに収まりません。"; return f; }
        const double could = kept(bytes), part = pc.keeps ? could : 0, lies = std::min(1.0, room / bytes), read = share * bytes * std::pow(1 - lies, family == "gpt-oss" ? 5.5 : 10), work = pc.copies > 0 ? share * bytes / (way * pc.copies) : 0; const auto takes = [&](double disk) { return 0.02 + work + read * (part / cached + (1 - part) / disk); }; f.fits = "yes";
        if (share > 0 && pc.disk > 0 && pc.copies > 0) f.pace = 1 / takes(pc.disk); f.waits = share > 0 && takes(reads) > 1;
        if (share > 0 && (f.pace > 0 ? f.pace < 2 : read > 1e9)) { f.fits = "slow"; f.why = part == 1 ? "メモリに入りきらない部分を、1語ごとに" + gb(read) + "ほど、" + there : "メモリに入りきらない部分を、1語ごとにSSDから" + gb(read * (1 - part)) + "ほど読むため、遅くなります。" + (could > 0.2 && !pc.keeps ? hint : ""); }
        return f;
    }
    if (all <= room) { f.fits = "yes"; if (pc.copies > 0) f.pace = 1 / (rest + all / (way * pc.copies)); f.waits = f.pace > 0 && f.pace < 1; return f; }
    const double read = all - room, work = pc.copies > 0 ? rest + all / (way * pc.copies) : 0, could = kept(read), part = pc.keeps ? could : 0; const auto takes = [&](double disk) { return work + read * (part / cached + (1 - part) / disk); }; f.fits = "slow"; f.waits = takes(reads) > 1; if (pc.disk > 0) f.pace = 1 / takes(pc.disk);
    if (part == 1) { f.why = "メモリに入りきらない約" + gb(read) + "を、1語書くごとに、" + there; return f; }
    f.why = "メモリに入りきらないので、1語書くごとにSSDから約" + gb(read * (1 - part)) + "を読みます。とても遅くなります。"; if (const double need = needs(std::max(0.0, all - card)); need <= pc.most) f.why += "「設定」の「使う量の上限」でメモリを" + more(need) + "GBにすると、速くなります。"; if (could > 0.2 && !pc.keeps) f.why += hint;
    return f;
}
}  // namespace mk
