#include "original.h"

#include <chrono>
#include <cstring>
#include <filesystem>
#include <numeric>
#include <stdexcept>
#include <thread>

namespace fs = std::filesystem;
namespace mk {
namespace {
const std::string kOriginal = "https://huggingface.co/Qwen/Qwen4-35B-A3B/resolve/c93e56b88723044caa5fb44d752795e41f7a0cc8/";
const std::string kChange = "https://huggingface.co/SC117/Qwen4-35B-A3B-abliterated-UD-GGUF/resolve/f0341d188c5a9b7b1189705216afc071a94646c7/Qwen4-35B-A3B-abliterated-P3-LoRA-r2-F16.gguf";
constexpr uint64_t kChangeBytes = 69074656, kPiece = uint64_t(32) << 20;
constexpr int kLayers = 40, kKeyHeads = 16, kHead = 128;
// The heads of the values: two to a key head in the original, one after the other here.
int64_t head_from(int64_t h) { return h % kKeyHeads * 2 + h / kKeyHeads; }
bool ends(const std::string& s, const char* e) { const size_t n = std::strlen(e); return s.size() >= n && !s.compare(s.size() - n, n, e); }
}  // namespace

Original::Original(const std::string& folder) : folder_(folder) {
    fs::create_directories(fs_path(folder_));
    const std::string index = folder_ + "/index.json", change = folder_ + "/change.gguf";
    auto keep = [&](const std::string& path, const std::string& url, uint64_t n) {
        if (fs::exists(fs_path(path))) return;
        const std::string b = get(url, 0, n); File f; f.create(path + ".part"); f.write_at(b.data(), b.size(), 0); f.close(); replace_file(path + ".part", path);
    };
    keep(index, kOriginal + "model.safetensors.index.json", 0); keep(change, kChange, kChangeBytes); change_ = std::make_unique<Gguf>(std::vector<std::string>{change});
    File f; f.open(index); std::string s(f.size(), 0); f.read_at(s.data(), s.size(), 0); const Json j = Json::parse(s); const Json* m = j.find("weight_map"); if (!m) throw std::runtime_error("the list of tensors is not what was expected");
    for (auto& [k, v] : m->o) where_[k] = v.s;
}
void Original::clear() { for (auto& e : fs::directory_iterator(fs_path(folder_))) if (const auto x = e.path().extension(); x == ".bf16" || x == ".part") fs::remove(e.path()); }

std::string Original::get(const std::string& url, uint64_t off, uint64_t n) {  // n = 0: all of it
    for (int i = 0; i < 5; i++) {
        if (i) std::this_thread::sleep_for(std::chrono::seconds(5 << i));
        std::vector<std::string> a{"curl", "--disable", "-fsSL", "--proto", "=https", "--connect-timeout", "30", "--speed-limit", "1000", "--speed-time", "60"};
        if (n) a.insert(a.end(), {"-r", std::to_string(off) + "-" + std::to_string(off + n - 1)});
        a.push_back(url); std::string out; if (!run_program(a, "", out) && (n ? out.size() == n : !out.empty())) return out;
    }
    throw std::runtime_error("could not read " + url);
}
const Original::Tensor& Original::tensor(const std::string& name) {
    if (auto it = tensors_.find(name); it != tensors_.end()) return it->second;
    const std::string file = where_.at(name), url = kOriginal + file; uint64_t n; std::memcpy(&n, get(url, 0, 8).data(), 8); if (n > (uint64_t(64) << 20)) throw std::runtime_error("bad header in " + file);
    const Json j = Json::parse(get(url, 8, n));
    for (auto& [k, v] : j.o) {
        const Json *at = v.find("data_offsets"), *shape = v.find("shape"); if (!at || !shape || v.str("dtype") != "BF16") continue;
        Tensor t{file, 8 + n + uint64_t(at->a.at(0).n), {}}; for (auto& d : shape->a) t.shape.push_back(int64_t(d.n)); tensors_[k] = t;
    }
    return tensors_.at(name);
}
void Original::fetch(const std::string& name, int64_t first, int64_t n, const std::string& to) {  // continued where an earlier attempt has stopped
    std::error_code ec; uint64_t have = fs::file_size(fs_path(to), ec); if (ec) have = 0;
    const Tensor& t = tensor(name); const int64_t nc = t.shape.back(); const uint64_t all = uint64_t(n * nc) * 2; if (have >= all) return;
    if (first < 0 || (first + n) * nc > std::accumulate(t.shape.begin(), t.shape.end(), int64_t(1), std::multiplies<>())) throw std::runtime_error("no such rows in " + name);
    File f; f.open_rw(to); for (uint64_t k; have < all; have += k) { k = std::min(kPiece, all - have); const std::string b = get(kOriginal + t.file, t.off + uint64_t(first * nc) * 2 + have, k); f.write_at(b.data(), k, have); }
}
void Original::whole(int layer) {
    for (const char* k : {"gate_up_proj", "down_proj"}) {
        const std::string n = (layer < kLayers ? "model.language_model.layers." + std::to_string(layer) : std::string("mtp.layers.0")) + ".mlp.experts." + k, to = file(n); const auto s = tensor(n).shape;
        if (!fs::exists(fs_path(to))) { fetch(n, 0, s.at(0) * s.at(1), to + ".part"); replace_file(to + ".part", to); }
    }
}
std::vector<float> Original::read(const std::string& name, int64_t first, int64_t n) {
    const bool all = fs::exists(fs_path(file(name))); const std::string from = all ? file(name) : file(name + "." + std::to_string(first) + "-" + std::to_string(n)); if (!all) fetch(name, first, n, from);
    const int64_t nc = tensor(name).shape.back(); File f; f.open(from); std::vector<uint16_t> h(size_t(n * nc)); f.read_at(h.data(), h.size() * 2, all ? uint64_t(first * nc) * 2 : 0); std::vector<float> w(h.size());
    for (size_t i = 0; i < h.size(); i++) { const uint32_t u = uint32_t(h[i]) << 16; std::memcpy(&w[i], &u, 4); }
    return w;
}
void Original::change(const std::string& name, int64_t first, int64_t n, int expert, std::vector<float>& w) {
    const GTensor* a = change_->find(name + ".lora_a"); if (!a) return;
    const GTensor& b = change_->get(name + ".lora_b"); const int64_t nc = int64_t(a->ne[0]), out = int64_t(b.ne[1]); std::vector<float> A(size_t(nc) * 2), B(size_t(n) * 2);  // its scale is 1
    change_->read_rows_f32(*a, uint64_t(expert) * 2, 2, A.data()); change_->read_rows_f32(b, uint64_t(expert * out + first), uint64_t(n), B.data());
    for (int64_t r = 0; r < n; r++) for (int64_t c = 0; c < nc; c++) w[size_t(r * nc + c)] += B[size_t(r) * 2] * A[size_t(c)] + B[size_t(r) * 2 + 1] * A[size_t(nc + c)];
}

std::vector<float> Original::rows(const std::string& name, int64_t first, int64_t n, int expert) {
    struct Part { std::string name; int64_t rows; int heads; };  // heads: rows of each head of the values, from row `rows - 32 * heads` on; 0: in order
    std::vector<Part> parts; const std::string W = ".weight"; auto is = [&](const char* e) { return ends(name, (e + W).c_str()); };
    std::string b = "model.language_model."; int layer = -1; if (name.rfind("blk.", 0) == 0) { layer = std::atoi(name.c_str() + 4); b = layer < kLayers ? b + "layers." + std::to_string(layer) + "." : "mtp.layers.0."; }
    for (int k = 0; k < 3; k++) if (is(k == 0 ? "ffn_gate_exps" : k == 1 ? "ffn_up_exps" : "ffn_down_exps")) {
        const std::string t = b + "mlp.experts." + (k < 2 ? "gate_up_proj" : "down_proj"); const auto& s = tensor(t).shape; const int64_t per = s.at(1), half = k < 2 ? per / 2 : per;
        auto w = read(t, expert * per + (k == 1 ? half : 0) + first, n); change(name, first, n, expert, w); return w;
    }
    auto hyper = [&](const std::string& h) { if (is("down_inject")) parts = {{h + "input_mix_weight_down.weight", 256, 0}, {h + "block_inject_weight.weight", 4, 0}}; else parts = {{h + "input_mix_weight_up.weight", 8192, 0}}; };
    auto one = [&](const std::string& t) { parts = {{b + t + W, INT64_MAX, 0}}; };
    if (name.find(".hc_attn_") != std::string::npos) hyper(b + "attn_hyper_connection."); else if (name.find(".hc_ffn_") != std::string::npos) hyper(b + "mlp_hyper_connection.");
    else if (is("attn_qkv_gate")) parts = {{b + "linear_attn.in_proj_qkv.weight", 8192, kHead}, {b + "linear_attn.in_proj_z.weight", 4096, kHead}};
    else if (is("ssm_beta_alpha")) parts = {{b + "linear_attn.in_proj_b.weight", 32, 1}, {b + "linear_attn.in_proj_a.weight", 32, 1}};
    else if (is("ssm_out")) one("linear_attn.out_proj");
    else if (is("attn_q")) one("self_attn.q_proj"); else if (is("attn_k")) one("self_attn.k_proj"); else if (is("attn_v")) one("self_attn.v_proj"); else if (is("attn_output")) one("self_attn.o_proj");
    else if (is("ffn_gate_shexp")) one("mlp.shared_expert.gate_proj"); else if (is("ffn_up_shexp")) one("mlp.shared_expert.up_proj"); else if (is("ffn_down_shexp")) one("mlp.shared_expert.down_proj");
    else if (is("ffn_gate_inp")) one("mlp.gate");
    else if (name == "output.weight") parts = {{"lm_head.weight", INT64_MAX, 0}};
    else if (is("output_hc_down")) one("hyper_connection_mixer.input_mix_weight_down"); else if (is("output_hc_up")) one("hyper_connection_mixer.input_mix_weight_up");
    else throw std::runtime_error("no original for " + name);
    std::vector<float> w; int64_t from = 0, left = n, at = first;
    for (auto& p : parts) {
        const int64_t a = at - from, k = std::min(left, p.rows - a); from += p.rows; if (a < 0 || k <= 0) continue;
        std::vector<float> x;
        if (!p.heads) x = read(p.name, a, k);
        else {  // moved rows: the whole part is read
            const int64_t values = p.rows - int64_t(32) * p.heads; const auto y = read(p.name, 0, p.rows); const int64_t nc = int64_t(y.size()) / p.rows; x.resize(size_t(k * nc));
            for (int64_t r = a; r < a + k; r++) { const int64_t v = r - values, s = v < 0 ? r : values + head_from(v / p.heads) * p.heads + v % p.heads; std::memcpy(&x[size_t((r - a) * nc)], &y[size_t(s * nc)], size_t(nc) * 4); }
        }
        w.insert(w.end(), x.begin(), x.end()); left -= k; at += k;
    }
    if (left) throw std::runtime_error("no such rows in " + name);
    if (is("ssm_out")) for (size_t i = 0; i < w.size(); i += 32 * kHead) {
        const std::vector<float> y(w.begin() + i, w.begin() + i + 32 * kHead); for (int64_t h = 0; h < 32; h++) std::memcpy(&w[i + size_t(h * kHead)], &y[size_t(head_from(h) * kHead)], kHead * 4);
    }
    change(name, first, n, 0, w); return w;
}

}  // namespace mk
