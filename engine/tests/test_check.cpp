// `modelkaizo check` on a small model that is written here: what it says must be true, and no damaged header may bring it down.
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <map>
#include <random>

#include "check.h"
#include "model.h"

using namespace mk;
namespace fs = std::filesystem;

static int bad = 0;
static void expect(const char* what, bool ok, const std::string& more = "") { std::printf("%-62s %s\n", what, ok ? "ok" : "FAILED"); if (!ok) { std::printf("  %s\n", more.c_str()); bad++; } }

struct Tensor { std::vector<uint64_t> ne; uint32_t type = G_F32; uint64_t offset = 0; bool misplaced = false; };
struct File_ {  // a GGUF file as it is written; the tests change it before
    std::map<std::string, int64_t> numbers; std::map<std::string, std::string> texts; std::map<std::string, Tensor> tensors;
    std::vector<std::string> tokens; uint64_t alignment = 32, list_length = 0, text_length = 0, more_tensors = 0;

    File_() {
        numbers = {{"llama.context_length", 4096}, {"llama.embedding_length", 256}, {"llama.block_count", 2}, {"llama.attention.head_count", 4}, {"llama.attention.head_count_kv", 2}, {"llama.feed_forward_length", 512}, {"tokenizer.ggml.eos_token_id", 257}};
        texts = {{"general.architecture", "llama"}, {"general.name", "small"}, {"tokenizer.ggml.model", "gpt2"}, {"tokenizer.ggml.pre", "gpt-2"}, {"tokenizer.chat_template", "{{'<|im_start|>' + m.role + '\\n' + m.content + '<|im_end|>\\n'}}"}};
        for (int b = 0, extra = 256; b < 256; b++) { const bool plain = (b >= 33 && b <= 126) || (b >= 161 && b <= 172) || b >= 174; const int c = plain ? b : extra++; tokens.push_back(c < 128 ? std::string(1, char(c)) : std::string{char(0xC0 | c >> 6), char(0x80 | (c & 63))}); }
        tokens.push_back("<|im_start|>"); tokens.push_back("<|im_end|>");
        auto& t = tensors; t["token_embd.weight"] = {{256, 258}, G_Q8_0}; t["output_norm.weight"] = {{256}}; t["output.weight"] = {{256, 258}, G_Q8_0};
        for (const std::string b : {"blk.0.", "blk.1."}) {
            t[b + "attn_norm.weight"] = {{256}}; t[b + "ffn_norm.weight"] = {{256}}; t[b + "attn_q.weight"] = {{256, 256}, G_Q4_K}; t[b + "attn_k.weight"] = t[b + "attn_v.weight"] = {{256, 128}, G_Q4_K}; t[b + "attn_output.weight"] = {{256, 256}, G_Q4_K};
            t[b + "ffn_gate.weight"] = t[b + "ffn_up.weight"] = {{256, 512}, G_Q4_K}; t[b + "ffn_down.weight"] = {{512, 256}, G_Q4_K};
        }
    }
    std::string bytes() const {
        std::string s = "GGUF"; const auto pod = [&](auto v) { s.append(reinterpret_cast<const char*>(&v), sizeof v); }; const auto text = [&](const std::string& t) { pod(uint64_t(t.size())); s += t; };
        pod(uint32_t(3)); pod(uint64_t(tensors.size() + more_tensors)); pod(uint64_t(numbers.size() + texts.size() + 4));
        for (auto& [k, v] : texts) { text(k); pod(uint32_t(8)); if (k == "general.name" && text_length) { pod(text_length); s += v; } else text(v); }
        for (auto& [k, v] : numbers) { text(k); pod(uint32_t(11)); pod(v); }
        text("general.alignment"); pod(uint32_t(10)); pod(alignment);
        text("llama.attention.layer_norm_rms_epsilon"); pod(uint32_t(6)); pod(1e-5f);
        text("tokenizer.ggml.tokens"); pod(uint32_t(9)); pod(uint32_t(8)); pod(uint64_t(tokens.size())); for (auto& t : tokens) text(t);
        text("tokenizer.ggml.token_type"); pod(uint32_t(9)); pod(uint32_t(5)); pod(list_length ? list_length : uint64_t(tokens.size())); for (size_t i = 0; i < tokens.size(); i++) pod(int32_t(i < 256 ? 1 : 3));
        uint64_t at = 0; for (auto& [k, t] : tensors) { text(k); pod(uint32_t(t.ne.size())); for (uint64_t n : t.ne) pod(n); pod(t.type); pod(t.misplaced ? t.offset : at); if (!t.misplaced) at += align_up(size(t), 32); }
        s.resize(align_up(s.size(), 32) + at); return s;
    }
    static uint64_t size(const Tensor& t) { uint64_t n = 1; for (uint64_t x : t.ne) n *= x; const auto i = gtype_info(t.type); return n / i.block * i.bytes; }
};

int main() {
    const std::string dir = (fs::temp_directory_path() / ("mk-check-" + std::to_string(std::random_device{}()))).string(); fs::create_directories(dir); const std::string gguf = dir + "/m.gguf", pack = dir + "/m.mkp";
    const auto put = [&](const std::string& s) { File f; f.create(gguf); if (!s.empty()) f.write_at(s.data(), s.size(), 0); };
    const auto look = [&](const std::string& s) { put(s); return check_model({gguf}, uint64_t(1) << 30); };
    const auto kinds = [](const Json& r) { std::string k; for (auto& p : r.find("problems")->a) k += (k.empty() ? "" : " ") + p.str("kind"); return k; };
    try {
        const File_ whole; const Json r = look(whole.bytes());
        expect("a sound model can be used", kinds(r).empty(), r.dump()); describe(r);
        write_pack({gguf}, pack, 1); Options o; o.path = pack; o.ram = uint64_t(1) << 30; o.threads = 1; o.context = 4096; auto m = open_model(o);
        expect("  the RAM it needs is what the real one needs", r.num("ram_least") == double(m->need().least) && r.num("ram_whole") == double(m->need().whole), r.dump());
        const double file = double(fs::file_size(pack)); expect("  the disk it needs is what the real one takes", r.num("disk") <= file && file < r.num("disk") + 100000, r.dump() + std::to_string(file)); m.reset();  // Windows does not replace a file that is open

        const auto content = [&] { File f; f.open(pack); std::string s(f.size(), 0); f.read_at(s.data(), s.size(), 0); return s; }; const std::string plain = content();
        File_ four; for (auto& [k, t] : four.tensors) t.ne.resize(4, 1);
        const Json r4 = look(four.bytes()); write_pack({gguf}, pack, 1); expect("four dimensions written for everything", kinds(r4).empty() && content() == plain, r4.dump());

        // What cannot be used must be refused with its reason.
        const auto refused = [&](const char* what, const char* kind, const std::function<void(File_&)>& change) { File_ f; change(f); const Json x = look(f.bytes()); expect(what, kinds(x) == kind, x.dump()); describe(x); };
        refused("unknown architecture", "architecture", [](File_& f) { f.texts["general.architecture"] = "mamba9"; for (const char* k : {"context_length", "embedding_length", "block_count", "attention.head_count"}) f.numbers[std::string("mamba9.") + k] = f.numbers[std::string("llama.") + k]; });
        refused("weights that cannot be computed", "weights", [](File_& f) { f.tensors["blk.1.ffn_up.weight"].type = G_IQ1_S; });
        refused("embeddings that cannot be computed", "weights", [](File_& f) { f.tensors["token_embd.weight"].type = G_IQ1_M; });
        refused("a part that the engine does not know", "tensors", [](File_& f) { f.tensors["blk.1.attn_unheard_of.weight"] = {{256}}; });
        refused("a missing matrix", "structure", [](File_& f) { f.tensors.erase("blk.1.attn_q.weight"); });
        refused("unknown rule for splitting text", "tokenizer", [](File_& f) { f.texts["tokenizer.ggml.pre"] = "unheard-of"; });
        for (const char* k : {"embedding_length", "block_count", "attention.head_count"}) for (int64_t n : {int64_t(0), int64_t(-1), int64_t(1) << 40}) refused((std::string(k) + " = " + std::to_string(n)).c_str(), "structure", [&](File_& f) { f.numbers[std::string("llama.") + k] = n; });
        refused("attention.head_count_kv = 0", "structure", [](File_& f) { f.numbers["llama.attention.head_count_kv"] = 0; });
        refused("expert_count without bound", "structure", [](File_& f) { f.numbers["llama.expert_count"] = int64_t(1) << 40; });

        // Numbers in a header that would overflow or take all memory.
        const auto damaged = [&](const char* what, const std::function<void(File_&)>& change) { refused(what, "file", change); };
        const uint64_t huge = ~uint64_t(0); const char* q = "blk.0.attn_q.weight";
        damaged("offset + size wraps around", [&](File_& f) { auto& t = f.tensors[q]; t.misplaced = true; t.offset = huge - 1000; });
        damaged("offset past the end", [&](File_& f) { auto& t = f.tensors[q]; t.misplaced = true; t.offset = 1 << 30; });
        const std::string sound = whole.bytes(); std::string t; const auto shape = [&](uint64_t a, uint64_t b) {  // instead of 256 x 258 in the header, without room for it in the file
            t = sound; const uint64_t was[2] = {256, 258}, is[2] = {a, b}; const size_t p = t.find(std::string(reinterpret_cast<const char*>(was), 16)); std::memcpy(&t[p], is, 16); return kinds(look(t));
        };
        expect("number of weights wraps around", shape(uint64_t(1) << 33, uint64_t(1) << 33) == "file"); expect("a row that is no whole number of blocks", shape(257, 258) == "file");
        expect("a matrix without rows", shape(256, 0) == "file"); expect("more rows than the file has room for", shape(256, 1 << 20) == "file");
        for (uint64_t a : {uint64_t(0), uint64_t(1) << 62, huge}) damaged(("alignment " + std::to_string(a)).c_str(), [&](File_& f) { f.alignment = a; });
        damaged("a list without bound", [&](File_& f) { f.list_length = huge; }); damaged("a list longer than the file", [&](File_& f) { f.list_length = 1 << 23; });
        damaged("a text without bound", [&](File_& f) { f.text_length = huge; }); damaged("more tensors than described", [&](File_& f) { f.more_tensors = 1000; }); damaged("tensors without bound", [&](File_& f) { f.more_tensors = uint64_t(1) << 60; });

        std::string types; for (const char* n : {"a/A-NVFP4.gguf", "a-UD-IQ1-S.gguf", "nvfp4x.gguf", "A-Q4_K_M.gguf", "a-it-q4_0.gguf", "a-UD-IQ2_M.gguf", "a-bf16.gguf", "a-Q8_0.gguf"}) types += unreadable_in(n) + ",";
        expect("a type nobody can read is seen in the name", types == "NVFP4,IQ1_S,,,,,,,", types);

        // Cut off anywhere, and with random bytes changed: any answer will do, but there must be one.
        size_t header = sound.find("output_norm.weight"), good = 0; for (size_t n = 0; n < header; n += 97) good += kinds(look(sound.substr(0, n))) == "file";
        expect("a header cut off anywhere", good == (header + 96) / 97);
        std::mt19937 rng(7); header = sound.rfind("token_embd.weight") + 64; int answers = 0;
        for (int i = 0; i < 600; i++) { std::string s = sound; for (int k = 1 + i % 4; k--;) s[rng() % header] = char(i % 3 ? rng() : rng() % 2 ? 0xFF : 0); describe(look(s)); answers++; }
        expect("random bytes changed", answers == 600);
    } catch (const std::exception& e) { std::printf("FAILED: %s\n", e.what()); bad++; }
    fs::remove_all(dir); std::printf(bad ? "%d failures\n" : "all ok\n", bad); return bad != 0;
}
