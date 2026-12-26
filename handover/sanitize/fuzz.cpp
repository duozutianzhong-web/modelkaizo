// fuzz TARGET SECONDS SEED CORPUS_FILES...   or   fuzz TARGET run FILE : a small coverage-guided loop
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <chrono>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <random>
#include <sstream>
#include <thread>
#include <sys/mman.h>
#include <sys/socket.h>
#include <unistd.h>
#include "server.cpp"
#include "decode.h"
#include "gguf.h"
#include "json.h"
#include "pack.h"
#include "web_search.h"
using namespace mk; using std::string;
extern "C" uint8_t cov_map[1 << 16]; extern "C" uint32_t cov_prev;
static string slurp(const string& p) { std::ifstream f(p, std::ios::binary); std::stringstream s; s << f.rdbuf(); return s.str(); }
static void spit(const string& p, const string& d) { std::ofstream(p, std::ios::binary) << d; }
static string work;
static std::vector<std::unique_ptr<Tokenizer>> toks; static std::vector<char> whole;
static void make_tokenizers() {
    for (const char* pre : {"qwen4", "qwen2", "llama3", "tekken", "gpt-4o", "gpt-2", "deepseek-v3", "gemma4", "spm"}) {
        PackDir d; const bool spm = !std::strcmp(pre, "spm"), raw = !std::strcmp(pre, "gemma4"); d.texts["tokenizer"] = spm ? "llama" : "gpt2"; if (!spm) d.texts["splitting"] = pre;
        if (spm || raw) { for (int b = 0; b < 256; b++) { char h[8]; std::snprintf(h, 8, "<0x%02X>", b); d.tokens.push_back(h); d.token_types.push_back(spm ? 6 : 1); } for (const char* t : {"\xE2\x96\x81", "a", "b", "ab", "\xE2\x96\x81" "a", "\xE2\x96\x81" "ab", "\xE3\x81\x82"}) { d.tokens.push_back(t); d.token_types.push_back(1); } }
        else { std::vector<int> bs; for (int b = 0; b < 256; b++) { bool p = (b >= 33 && b <= 126) || (b >= 161 && b <= 172) || b >= 174; int c = p ? b : 0; static int extra; if (!b) extra = 256; if (!p) c = extra++; string s; if (c < 128) s = char(c); else { s += char(0xC0 | c >> 6); s += char(0x80 | (c & 63)); } d.tokens.push_back(s); d.token_types.push_back(1); }
               for (const char* t : {"ab", "abc", "12"}) { d.tokens.push_back(t); d.token_types.push_back(1); } }
        d.merges = {"a b", "ab c", "1 2", "\xE2\x96\x81 a"};
        for (const char* t : {"<|im_start|>", "<|im_end|>"}) { d.tokens.push_back(t); d.token_types.push_back(3); } for (const char* t : {"<think>", "<thin", "<tool_call>"}) { d.tokens.push_back(t); d.token_types.push_back(4); }
        d.token_scores.assign(d.tokens.size(), -1); for (size_t i = 256; i < d.tokens.size(); i++) d.token_scores[i] = -float(i % 7);
        auto t = std::make_unique<Tokenizer>(); t->init(d); toks.push_back(std::move(t)); whole.push_back(!spm && !raw);
    }
}
static std::unique_ptr<Model> model; static std::vector<int> ids;
static Options tiny(const string& path) { Options o; o.path = path; o.ram = 1000000000; o.threads = 2; o.io_threads = 1; o.context = 256; o.max_batch = 64; return o; }
static void t_json(const string& d) { Json j = Json::parse(d); const string a = j.dump(), b = Json::parse(a).dump(); if (a != b) { std::fprintf(stderr, "not stable:\n%s\n%s\n", a.c_str(), b.c_str()); std::abort(); } }
static void t_web(const string& d) { auto r = WebSearch::parse(d); for (auto& t : toks) { auto x = r; condense(*t, x, "ab 12 \xE3\x81\x82\xE3\x81\x84 token", 300, 1); break; } }
static void t_condense(const string& d) { const size_t k = d.size() / 3; std::vector<WebSource> s(2); for (int i = 0; i < 2; i++) { s[i].url = i ? "http://" + d.substr(0, 20) : "https://www.a.b/c"; s[i].title = d.substr(0, 9); s[i].excerpts = {d.substr(i * k, k), d.substr(k)}; } condense(*toks[d.size() % toks.size()], s, d.substr(0, 60), 300, 1); }
static void t_tok(const string& d) { for (size_t i = 0; i < toks.size(); i++) { const auto v = toks[i]->encode(d); const string b = toks[i]->decode(v); if (b != d && whole[i]) { std::fprintf(stderr, "tokenizer %zu changes the text\n", i); std::abort(); } ChatWriter w(*toks[i]); w.layout(d); w.text(d.substr(0, 5)); w.flush(); Utf8Stream u; string r; for (size_t p = 0; p < d.size(); p += 3) r += u.push(d.substr(p, 3)); r += u.flush(); for (char c : r) (void)c; } }
static void t_format(const string& d) { for (const char* a : {"", "qwen4exp"}) { auto f = ChatFormat::detect(a, d, "<s>", "</s>", d.size() % 2); f.open(true); f.question(d, false, true); f.answered("x", d); f.answered("", d); } }
static void t_http(const string& d) { int s[2]; if (::socketpair(AF_UNIX, SOCK_STREAM, 0, s)) std::abort(); int big = 1 << 22; ::setsockopt(s[0], SOL_SOCKET, SO_SNDBUF, &big, sizeof big); ::send(s[0], d.data(), d.size(), MSG_DONTWAIT); ::shutdown(s[0], SHUT_WR); Request r; receive(s[1], r); ::close(s[0]); ::close(s[1]); }
static void run_model(const string& pack) { auto m = open_model(tiny(pack)); auto s = m->new_state(); std::vector<int> t = {1, 2, 3, 4, 5}; std::vector<float> lg(m->vocab_out()); m->forward(*s, t.data(), 5, lg.data(), 1); }
static void t_gguf(const string& d) { spit(work + "/x.gguf", d); std::filesystem::remove(work + "/x.mkp"); write_pack({work + "/x.gguf"}, work + "/x.mkp", 1); run_model(work + "/x.mkp"); }
static void t_ggufhead(const string& d) { spit(work + "/x.gguf", d); Gguf g({work + "/x.gguf"}); for (auto& [n, t] : g.tensors) g.read_f32(t); }
static void t_pack(const string& d) { spit(work + "/x.mkp", d); run_model(work + "/x.mkp"); }
static string blob(const string& d, size_t& p) { uint32_t n = 0; if (p + 4 <= d.size()) std::memcpy(&n, &d[p], 4); p = std::min(p + 4, d.size()); string r = d.substr(p, n); p = std::min(d.size(), p + std::min<size_t>(n, d.size())); return r; }
static void t_state(const string& d) {  // three files in one: state, kv, rec
    size_t p = 0; const string a = blob(d, p), b = blob(d, p), c = blob(d, p); spit(work + "/s", a); spit(work + "/m.kv", b); spit(work + "/m.rec", c);
    auto s = model->new_state(work + "/m"); model->load(*s, work + "/s"); std::vector<float> lg(model->vocab_out()); for (int x : s->meta) (void)x;
    std::vector<char> gone = s->forgotten(); model->tok.decode(s->tokens); model->forward(*s, ids.data(), 9, lg.data(), 1); model->accept(*s, 3); model->save(*s, work + "/s2");
}
static Monitor& watch() { static Activity a; static Monitor m(a, Json::object(), 1e9, "/tmp", 60); return m; }
static ChatEngine& engine() { static ChatEngine* e = [] { std::filesystem::remove_all(work + "/chats"); auto* e = new ChatEngine(*model, work + "/chats", WebSearch("https://127.0.0.1:9/")); std::thread([e] { e->work(); }).detach(); return e; }(); return *e; }
static void t_chat(const string& d) {  // chat.json as somebody has changed it
    auto& e = engine(); const string dir = work + "/chats/a1"; std::filesystem::create_directories(dir); spit(dir + "/chat.json", d); try { e.list(); } catch (const std::exception&) {}
    for (const char* q : {R"({"chat":"a1","text":"hello","options":{"temperature":0,"max_tokens":4}})", R"({"chat":"a1","again":true,"options":{"temperature":0,"max_tokens":4}})"}) try { if (auto a = e.ask(Json::parse(q))) a->follow([](const string&) { return true; }); } catch (const std::exception&) {}
    try { e.read("a1"); e.list(); } catch (const std::exception&) {} e.remove("a1");
}
static void t_send(const string& d) {  // the request, with everything it can hold
    auto& e = engine(); const string h = "POST /api/send HTTP/1.1\r\nHost: localhost:8245\r\nContent-Type: application/json\r\nContent-Length: " + std::to_string(d.size()) + "\r\n\r\n" + d;
    for (int i = 0; i < 2; i++) { int s[2]; if (::socketpair(AF_UNIX, SOCK_STREAM, 0, s)) std::abort(); int big = 1 << 22; for (int k : s) ::setsockopt(k, SOL_SOCKET, SO_SNDBUF, &big, sizeof big); ::send(s[0], h.data(), h.size(), MSG_DONTWAIT); ::shutdown(s[0], SHUT_WR); handle(s[1], e, watch(), 8245); ::close(s[0]); ::close(s[1]); }
    for (auto& f : std::filesystem::directory_iterator(work + "/chats")) if (const string n = f.path().filename().string(); n[0] != '.') e.remove(n);
}
struct Target { const char* name; void (*f)(const string&); std::vector<string> words; };
static const Target kTargets[] = {
    {"json", t_json, {"\\u", "\\ud83d\\ude00", "true", "null", "1e999", "-", "nan", "inf", "[[", "{\"a\":", "\\", "\"", ",", "]", "}", "0x1p3", "1e-320", "123456789012345678"}},
    {"web", t_web, {"\ndata: ", "\"result\":", "\"content\":", "\"error\":", "\"excerpts\":[", "\"url\":\"https://", "[a](b)", "**", "|a|b|\\n|-|-|\\n", "\\n#", "\"results\":", "\"structuredContent\":"}},
    {"condense", t_condense, {"[a](b)", "[[", "](x)", "![", "<b>", "</", "**", "__", "\n#", "\n|a|b|\n", "\r", "...", "\xE3\x80\x82", ". ", "\xE3\x81\x82", "ab", "12"}},
    {"tok", t_tok, {"<think>", "<|im_start|>", "<|im_end", "<thin", "'s", "'LL", " '", "\r\n", "  \n", "\xE3\x81\x82", "\xCC\x81", "\xF0\x9F\x98\x80", "\xC5\xBF", "\xE4\xB8\x80", "123", "abc", "Ab", "///"}},
    {"format", t_format, {"<|im_start|>", "<|im_start|>system\\n", "'", "\"", "set system_message", "=", "strftime_now('%d')", "add_generation_prompt", "</think>", "[INST]", "[gMASK]", "Reasoning Effort: ", "bos_token", "+", "today", "yesterday", "\\n", "[SYSTEM_PROMPT]", "<|start_of_role|>", "<|start_header_id|>", "set default_system_message", "\"You are a helpful AI assistant named SmolLM", "%c%c%c%c%c%c%c%c%c", "<think>\\n\\n</think>"}},
    {"http", t_http, {"\r\n", "\r\n\r\n", ":", "Content-Length: ", "GET / HTTP/1.1", " ", "?", "99999999999999999999", "-1"}},
    {"gguf", t_gguf, {}}, {"ggufhead", t_ggufhead, {}}, {"pack", t_pack, {}}, {"state", t_state, {}},
    {"chat", t_chat, {"\"messages\":", "\"role\":", "\"user\"", "\"assistant\"", "\"text\":", "\"steps\":[", "\"call\":", "\"result\":", "\"think\":", "\"sources\":[", "\"n\":", "1e999", "null", "[]", "{}", "\"updated\":", "\"title\":", "-1", "1e300"}},
    {"send", t_send, {"\"chat\":", "\"text\":", "\"again\":true", "\"options\":{", "\"seed\":", "-1", "1e300", "\"temperature\":", "\"top_p\":", "\"top_k\":", "\"max_tokens\":2", "\"search\":true", "\"effort\":\"high\"", "null", "nan"}},
};
int main(int n, char** v) {
    if (n < 4) return 2;
    const Target* T = nullptr; for (auto& t : kTargets) if (!std::strcmp(t.name, v[1])) T = &t; if (!T) return 2;
    work = string("/tmp/claude-0/s/353313142956/scratchpad/sanitize/w-") + v[1] + (std::getenv("TAG") ? std::getenv("TAG") : ""); std::filesystem::create_directories(work);
    make_tokenizers(); if (const char* p = std::getenv("MODEL")) { model = open_model(tiny(p)); for (int i = 0; i < 64; i++) ids.push_back(i * 7 % model->vocab); }
    auto once = [&](const string& d) { try { T->f(d); return true; } catch (const std::exception& e) { static const bool say = std::getenv("SAY"); if (say) std::fprintf(stderr, "  message: %s\n", e.what()); return false; } };
    if (!std::strcmp(v[2], "run")) { for (int i = 3; i < n; i++) { std::printf("%s: %s\n", v[i], once(slurp(v[i])) ? "accepted" : "refused"); std::fflush(stdout); } return 0; }
    const double secs = std::atof(v[2]); std::mt19937_64 rng(std::atoll(v[3])); std::vector<string> corpus; for (int i = 4; i < n; i++) corpus.push_back(slurp(v[i])); if (corpus.empty()) corpus.push_back("");
    // The input under test always stands in a file, also after a crash.
    const string now = work + "/input"; const int fd = ::open(now.c_str(), O_RDWR | O_CREAT | O_TRUNC, 0644); std::vector<uint8_t> seen(sizeof cov_map); long runs = 0, taken = 0; const int most = std::getenv("MOST") ? std::atoi(std::getenv("MOST")) : 1 << 16;
    const auto t0 = std::chrono::steady_clock::now(); auto gone = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); };
    auto try_one = [&](const string& d) {
        if (::ftruncate(fd, 0) || ::pwrite(fd, d.data(), d.size(), 0) < 0) std::abort();
        std::memset(cov_map, 0, sizeof cov_map); cov_prev = 0; const double a = gone(); ::alarm(60); once(d); ::alarm(0); runs++; if (gone() - a > 5) { std::printf("slow: %.1f s, %zu bytes\n", gone() - a, d.size()); spit(work + "/slow" + std::to_string(runs), d); }
        bool fresh = false; for (size_t i = 0; i < sizeof cov_map; i++) if (const uint8_t c = cov_map[i]) { const uint8_t b = c < 4 ? 1 << (c - 1) : c < 8 ? 8 : c < 16 ? 16 : c < 32 ? 32 : c < 128 ? 64 : 128; if (b & ~seen[i]) { seen[i] |= b; fresh = true; } }
        return fresh;
    };
    for (size_t i = 0; i < corpus.size(); i++) try_one(corpus[i]);
    auto num = [&]() -> uint64_t { static const uint64_t k[] = {0, 1, 2, 3, 7, 8, 15, 16, 31, 63, 64, 127, 128, 255, 256, 1000, 4096, 65535, 65536, 0x7fffffff, 0x80000000, 0xffffffff, 0x100000000, 0x7fffffffffffffff, 0x8000000000000000, 0xffffffffffffffff, 0x4000000000000000, 0x2000000000000001}; return k[rng() % std::size(k)]; };
    // Models and states: the parts of the file that are not weights are changed most. FOCUS=from-to,... restricts where.
    std::vector<std::pair<size_t, size_t>> focus; if (const char* f = std::getenv("FOCUS")) for (const char* p = f; *p;) { char* e; const size_t a = std::strtoull(p, &e, 10), b = std::strtoull(e + 1, &e, 10); focus.push_back({a, b}); p = *e ? e + 1 : e; }
    while (gone() < secs) {
        string d = corpus[rng() % 3 ? corpus.size() - 1 - rng() % std::min<size_t>(corpus.size(), 1 + corpus.size() / 4) : rng() % corpus.size()];
        auto place = [&]() -> size_t { if (d.empty()) return 0; if (!focus.empty() && rng() % 8) { auto [a, b] = focus[rng() % focus.size()]; if (b <= d.size()) return a + rng() % (b - a); } return rng() % d.size(); };
        for (int k = 1 + (rng() % 2 ? 0 : rng() % 6); k--;) switch (const size_t p = place(); rng() % (focus.empty() ? 11 : 6)) {
            case 0: if (!d.empty()) d[p] ^= char(1 << rng() % 8); break;
            case 1: if (!d.empty()) d[p] = (char)rng(); break;
            case 2: case 3: { const uint64_t x = rng() % 3 ? num() : num() + rng() % 5 - 2; const size_t w = size_t(1) << rng() % 4; if (p + w <= d.size()) std::memcpy(&d[p], &x, w); break; }
            case 4: if (p < d.size() && rng() % 4 == 0) d.resize(p); break;
            case 5: { const size_t w = size_t(4) << rng() % 2; if (p + w <= d.size()) { uint64_t x = 0; std::memcpy(&x, &d[p], w); x += rng() % 33 - 16; std::memcpy(&d[p], &x, w); } break; }
            case 6: if (!d.empty()) d.erase(p, 1 + rng() % 16); break;
            case 7: if (!d.empty()) { const string s = d.substr(p, 1 + rng() % (rng() % 4 ? 32 : 2000)); for (int r = rng() % 8 ? 1 : rng() % 50; r--;) d.insert(place(), s); } break;
            case 8: { const string& o = corpus[rng() % corpus.size()]; if (!o.empty()) d.insert(p, o.substr(rng() % o.size(), 1 + rng() % 200)); break; }
            default: if (!T->words.empty()) { const string& w = T->words[rng() % T->words.size()]; if (rng() % 3 || p + w.size() > d.size()) d.insert(p, w); else d.replace(p, w.size(), w); } break;
        }
        if (focus.empty() && d.size() > (size_t)most) d.resize(most);
        if (try_one(d)) { corpus.push_back(d); taken++; }
    }
    size_t edges = 0; for (uint8_t s : seen) edges += s != 0; std::printf("%s: %ld runs, %zu places reached, %zu inputs kept, no crash\n", v[1], runs, edges, corpus.size());
    if (std::getenv("KEEP")) { std::filesystem::create_directories(work + "/kept"); int i = 0; for (auto& c : corpus) spit(work + "/kept/" + std::to_string(i++), c); }
}
