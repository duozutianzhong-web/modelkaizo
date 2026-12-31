#include "transformer.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <utility>

#include "drafter.h"
#include "state_file.h"

namespace mk {
namespace {
constexpr int kAll = 1 << 30;  // as a pattern: if there is a window, all layers have it unless the file says otherwise
// What the metadata does not say.
struct Kind { const char* name; bool pairs; bool gelu = false; bool scale_embedding = false; int pattern = 0; bool experts_normalised = true, norm_last = false; };
const Kind kKinds[] = {
    {"llama", true}, {"mistral3", true}, {"qwen2", false}, {"qwen3", false}, {"qwen2moe", false, false, false, 0, false}, {"qwen3moe", false}, {"olmoe", false, false, false, 0, false}, {"olmo2", false, false, false, 4},
    {"granite", true}, {"granitemoe", true}, {"gemma", false, true, true}, {"gemma2", false, true, true, 2}, {"gemma3", false, true, true, 6},
    {"glm4", true}, {"glm4moe", false}, {"phi3", false}, {"smollm3", true}, {"internlm2", true}, {"seed_oss", false}, {"hunyuan-dense", false, false, false, 0, true, true}, {"ernie4_5", true}, {"deepseek2", true, false, false, 0, false}, {"muse-glimmer", true, false, false, 4}, {"gemma4", false, true, true, 6}, {"gpt-oss", false, false, false, 2}, {"flint", false, false, false, 2},
    {"qwen3next", false}, {"qwen35", false}, {"qwen35moe", false}, {"qwen2vl", false}, {"qwen3vl", false}, {"qwen3vlmoe", false}, {"lfm2", false, false, false, kAll}, {"lfm2moe", false}, {"lfm3", false, false, false, kAll}, {"spark2_5", false, false, false, kAll}, {"step35", false, false, false, kAll, false},
    {"nemotron_h", false}, {"nemotron_h_moe", false, false, false, 0, false}, {"granitehybrid", true},
};
const Kind& kind_of(const std::string& arch) { for (auto& k : kKinds) if (arch == k.name) return k; throw std::runtime_error("unsupported architecture: " + arch); }
// SiLU is limited after it was applied; as it grows from there on, that is the same as limiting what goes in.
float before_silu(float limit) { double a = limit, b = a + 1; for (int i = 0; i < 60; i++) { const double m = (a + b) / 2; (m / (1 + std::exp(-m)) < limit ? a : b) = m; } return float(a); }
constexpr uint64_t kMagic = 0x3253544b4dull, kOlder = 0x3153544b4dull;  // "MKTS2", "MKTS1"
}  // namespace

const std::vector<std::string>& Transformer::architectures() { static const auto v = [] { std::vector<std::string> r; for (auto& k : kKinds) r.push_back(k.name); return r; }(); return v; }

Transformer::Transformer(const Options& o) : Model(o) {
    auto& d = ws->dir; const std::string arch = d.text("architecture"); const Kind& kind = kind_of(arch); name = d.text("name").empty() ? arch : d.text("name");
    dim_ = d.count("embedding_length"); layers_ = d.count("layers"); { const auto& h = d.list("attention.head_count"); const int64_t most = h.empty() ? 0 : *std::max_element(h.begin(), h.end()); if (most < 1 || most > 1 << 16) throw std::runtime_error("unsupported model shape"); heads_ = (int)most; } latent_ = (int)d.i("attention.kv_lora_rank", 0); hd_ = (int)(latent_ ? d.i("attention.key_length_mla") : d.i("attention.key_length", dim_ / heads_)); vd_ = (int)d.i("attention.value_length_mla", hd_); ff_ = (int)d.i("feed_forward_length", 0);
    const int hd_local = (int)d.i("attention.key_length_swa", hd_), turned = (int)d.i("rope.dimension_count", hd_), rot = rope_[0].dims = arch == "step35" ? turned / 2 : turned; rope_[1].dims = (int)d.i("rope.dimension_count_swa", std::min(turned, hd_local));
    const bool muse = arch == "muse-glimmer", gemma4 = arch == "gemma4"; const bool nemotron = arch.rfind("nemotron_h", 0) == 0, mamba = nemotron || arch == "granitehybrid"; square_ = nemotron; eps_ = (float)d.real(nemotron && !d.reals.count("attention.layer_norm_rms_epsilon") ? "attention.layer_norm_epsilon" : "attention.layer_norm_rms_epsilon"); post_eps_ = muse ? 1e-8f : eps_; embed_norm_ = muse; norm_values_ = gemma4; ones_.assign(std::max({dim_, hd_, hd_local}), 1.0f); pairs_ = kind.pairs; norm_last_ = kind.norm_last; gelu_ = kind.gelu; erf_ = arch == "spark2_5";
    const int64_t trained = d.i("context_length", 32768); capacity_ = align_up(opt.context > 0 ? std::min(opt.context, trained) : trained, 64);
    embed_scale_ = kind.scale_embedding ? std::sqrt((float)dim_) : (float)d.r("embedding_scale", 1); residual_scale_ = (float)d.r("residual_scale", 1); logit_scale_ = (float)d.r("logit_scale", 1); if (!muse) logit_scale_ = 1 / logit_scale_;
    attn_cap_ = (float)d.r("attn_logit_softcapping", 0); final_cap_ = (float)d.r("final_logit_softcapping", 0);
    attn_scale_ = (float)d.r("attention.scale", 0); if (attn_scale_ == 0) attn_scale_ = gemma4 ? 1 : 1 / std::sqrt((float)hd_);
    own_ = (int)d.i("embedding_length_per_layer_input", 0);
    if ((arch == "gemma2" && layers_ == 46) || (arch == "gemma3" && layers_ == 62)) attn_scale_ = 1 / std::sqrt(float(dim_ / heads_));  // the 27B sizes
    if (dim_ % 16 || hd_ < 16 || hd_ % 16 || hd_ > 1024 || hd_local < 16 || hd_local % 16 || hd_local > 1024 || vd_ < 16 || vd_ % 16 || vd_ > 1024 || own_ < 0 || own_ % 16 || own_ > 4096 || rot < 0 || rot % 2 || rot > hd_ || rope_[1].dims < 0 || rope_[1].dims % 2 || rope_[1].dims > hd_local ||
        latent_ < 0 || latent_ % 16 || latent_ > 1024 - rot || (latent_ && rot % 16)) throw std::runtime_error("unsupported model shape");
    if (temper_ = (float)d.r("attention.temperature_scale", 0); temper_ != 0) temper_len_ = d.i("rope.scaling.original_context_length", trained);
    if (kind.pattern) window_ = d.i("attention.sliding_window", arch == "gemma2" ? 4096 : 0);

    const double base = d.r("rope.freq_base", 10000), base_local = d.r("rope.freq_base_swa", arch == "gemma3" ? 10000 : base); const std::string scaling = d.text("rope.scaling.type");
    const double stretch = scaling == "linear" ? d.r("rope.scaling.factor", 1) : 1; std::vector<float> factor; const std::string longer = "rope_factors_long.weight";
    if (d.vecs.count("rope_freqs.weight")) factor = ws->read_vec("rope_freqs.weight");
    if (d.vecs.count(longer)) { factor = ws->read_vec(capacity_ > d.i("rope.scaling.original_context_length", 0) ? longer : "rope_factors_short.weight"); rope_mag_ = (float)d.r("rope.scaling.attn_factor", 1); }
    double from = 0, to = 0, k_yarn = 0; const bool yarn = scaling == "yarn" && d.r("rope.scaling.factor", 1) > 1;
    if (yarn) {  // slow rotations are stretched to the longer context, fast ones kept, with a ramp in between
        k_yarn = d.r("rope.scaling.factor", 1); const double old = (double)d.i("rope.scaling.original_context_length", d.i("context_length")), lm = d.r("rope.scaling.yarn_log_multiplier", 0) * (arch == "deepseek2" ? 1 : 0.1);
        auto corner = [&](double turns) { return rot * std::log(old / (turns * 2 * 3.14159265358979323846)) / (2 * std::log(base)); };
        from = std::max(0.0, std::floor(corner(d.r("rope.scaling.yarn_beta_fast", 32)))); to = std::min(rot - 1.0, std::ceil(corner(d.r("rope.scaling.yarn_beta_slow", 1))));
        const double grow = 1 + 0.1 * std::log(k_yarn), all = 1 + lm * std::log(k_yarn); if (!lm) rope_mag_ = (float)grow; else if (arch != "deepseek2") rope_mag_ = float(grow / all);
        if (arch == "deepseek2") attn_scale_ *= float(lm ? all * all : grow * grow);
    }
    if (!factor.empty() && (int)factor.size() < rot / 2) throw std::runtime_error("the model lacks some of its rotation factors");
    for (int i = 0; i < rot / 2; i++) { double w = std::pow(base, -2.0 * i / rot) / stretch / (factor.empty() ? 1 : factor[i]); if (yarn) { const double keep = 1 - std::clamp((i - from) / std::max(0.001, to - from), 0.0, 1.0); w *= keep + (1 - keep) / k_yarn; } rope_[0].freq.push_back(w); }
    for (int i = 0; i < rope_[1].dims / 2; i++) rope_[1].freq.push_back(std::pow(base_local, -2.0 * i / rope_[1].dims) / (arch == "gemma2" ? stretch : 1));
    const bool oss = arch == "gpt-oss", flint = arch == "flint"; if (oss || flint) rope_[1] = rope_[0];

    const auto &qh = d.list("attention.head_count"), &kvh = d.ints.count("attention.head_count_kv") ? d.list("attention.head_count_kv") : qh; const auto pat = d.ints.find("attention.sliding_window_pattern");
    auto by_layer = [&](const std::vector<int64_t>& v) { return v.size() == 1 || (int64_t)v.size() >= layers_; };
    if (!by_layer(qh) || !by_layer(kvh) || (pat != d.ints.end() && (!by_layer(pat->second) || (pat->second.size() == 1 && pat->second[0] < 1)))) throw std::runtime_error("unsupported model shape");
    const int remembering = layers_ - (int)std::clamp<int64_t>(d.i("attention.shared_kv_layers", 0), 0, layers_);
    if (mamba) { net_ = {d.count("ssm.group_count"), d.count("ssm.time_step_rank"), d.count("ssm.inner_size") / d.count("ssm.time_step_rank"), (float)d.r("ssm.norm_epsilon", eps_)}; net_.keys = d.count("ssm.state_size"); net_.grouped = true; if (net_.keys % 16 || net_.keys > 1024) throw std::runtime_error("unsupported model shape"); }
    else if (d.i("ssm.group_count", 0)) net_ = {d.count("ssm.group_count"), d.count("ssm.time_step_rank"), d.count("ssm.state_size"), eps_}, net_.silu = true, net_.grouped = arch == "qwen3next", net_.key_eps = eps_;
    if ((net_.dim || mamba) && (own_ || d.i("ssm.conv_kernel") != 4 || net_.dim < 64 || net_.dim % 64 || net_.dim > 256 || net_.heads > 4096 || net_.heads % net_.key_heads)) throw std::runtime_error("unsupported model shape");
    const auto rec = d.ints.find("attention.recurrent_layers"); const int every = d.count("full_attention_interval", 4); int nets = 0;
    reach_ = d.count("shortconv.l_cache", 1) - 1; if (reach_ > 63) throw std::runtime_error("unsupported model shape");
    for (int l = 0; l < layers_; l++) {  // what each layer has to remember, which decides how much room is left for the weights
        Layer y{}; y.from = l; y.heads = (int)std::clamp<int64_t>(qh[qh.size() > 1 ? l : 0], 0, 1 << 16); y.kv_heads = latent_ ? 1 : (int)std::clamp<int64_t>(kvh[kvh.size() > 1 ? l : 0], 0, y.heads + 1);
        if (nemotron && d.list("feed_forward_length").at(d.list("feed_forward_length").size() > 1 ? l : 0) > 0) y.sort = Layer::Nothing; else if (mamba) { if (!y.kv_heads) y.sort = Layer::Mamba, y.slot = nets++; }
        else if (net_.dim && (rec != d.ints.end() ? rec->second.at(l) != 0 : (l + 1) % every != 0)) y.sort = Layer::Delta, y.slot = nets++; else if (reach_ > 0 && !y.kv_heads) y.sort = Layer::Conv, y.slot = (int)pasts_.size(), pasts_.push_back({dim_, reach_});
        if (y.sort != Layer::Attention) { y.kv_heads = 0; L_.push_back(y); continue; }
        if (!y.heads || !y.kv_heads || y.heads % y.kv_heads) throw std::runtime_error("unsupported model shape");
        if (window_ > 0) { if (pat != d.ints.end() && pat->second.size() > 1) y.local = pat->second[l] != 0; else { const int p = pat != d.ints.end() ? (int)pat->second[0] : kind.pattern; y.local = l % p < p - 1; } }
        y.key = y.value = latent_ ? latent_ + rot : y.local ? hd_local : hd_;
        y.from = l < remembering ? l : remembering - (y.local ? 2 : 1); if (y.from < 0 || (y.from != l && (L_[y.from].local != y.local || L_[y.from].kv_heads != y.kv_heads))) throw std::runtime_error("unsupported sharing of the attention memory");
        L_.push_back(y); record_ += remembered(l);
    }
    for (int l = 0; l < layers_; l++) L_[l].shared_memory = L_[l].from == l && std::any_of(L_.begin() + l + 1, L_.end(), [&](const Layer& y) { return y.from == l; });
    if (opt.context <= 0) while (capacity_ > 4096 && state_bytes() > (opt.ram ? opt.ram : usual_ram_bytes()) / 4) capacity_ = align_up(capacity_ / 2, 64), shortened = true;  // what a conversation may take is set aside at the start
    opt.context = capacity_; const uint64_t work = (uint64_t(200) << 20) + uint64_t(opt.max_batch) * layers_ * own_ * 4; const std::string guess = opt.path + ".guess"; const uint64_t given = opt.ram;
    if (opt.draft && !opt.hollow && std::filesystem::exists(fs_path(guess))) try {
        if (!given) opt.ram = usual_ram_bytes();  // which is not raised for guesses
        open_card();
        if (BlockDrafter::is(guess)) { block_ = std::make_shared<BlockDrafter>(guess, dim_, layers_, (int64_t)d.embed.rows); open_weights(work + block_->bytes + uint64_t(opt.max_batch) * dim_ * 4, 0, layers_); }
        else {
        auto s = std::make_shared<Drafter>(guess, dim_); uint64_t all = 0, experts = 0; for (auto& [n, m] : d.mats) all += m.bytes; for (auto& e : d.experts) for (auto& p : e.part) experts += p.bytes * d.count("expert_count");
        if (room_to_guess(opt.ram, work + state_bytes() + opt.besides + s->bytes, all, card ? card->left() : 0, experts)) { draft_ = std::move(s); open_weights(work + draft_->bytes, 0, layers_); }
        }
    } catch (const std::exception& e) { std::fprintf(stderr, "no guesses: %s\n", e.what()); draft_ = nullptr; block_ = nullptr; }
    if (!draft_ && !block_) { opt.ram = given; open_weights(work, 0, layers_); }
    for (int l = 0; l < layers_; l++) {
        const std::string b = "blk." + std::to_string(l) + "."; Layer& y = L_[l];
        auto M = [&](const char* n) { return d.mats.count(b + n + ".weight") ? ws->mat(b + n + ".weight") : QMat{}; };
        auto V = [&](const std::string& n) { return d.vecs.count(b + n) ? ws->vec(b + n) : nullptr; };
        y.q = M("attn_q"); y.k = M("attn_k"); y.v = M("attn_v"); y.qkv = M("attn_qkv"); y.o = M("attn_output"); y.og = M("attn_gate"); y.qa = M("attn_q_a"); y.qup = M("attn_q_b"); y.kva = M("attn_kv_a_mqa"); y.kup = M("attn_k_b"); y.vup = M("attn_v_b"); y.qan = V("attn_q_a_norm.weight"); y.kvan = V("attn_kv_a_norm.weight"); y.gate = M("ffn_gate"); y.up = M("ffn_up"); y.down = M("ffn_down");
        y.an = V("attn_norm.weight"); y.pan = V("post_attention_norm.weight"); y.fn = V("ffn_norm.weight"); y.pfn = V("post_ffw_norm.weight"); y.qn = V("attn_q_norm.weight"); y.kn = V("attn_k_norm.weight");
        y.qb = V("attn_q.bias"); y.kb = V("attn_k.bias"); y.vb = V("attn_v.bias"); y.ob = V("attn_output.bias"); y.qkvb = V("attn_qkv.bias");
        if (!y.fn && y.pan && !y.pfn) std::swap(y.fn, y.pan);  // some files call the norm before the feed-forward part that
        y.full_norm = y.qn && ws->vec_len(b + "attn_q_norm.weight") > (uint64_t)y.key;
        const bool compressed = y.kva.data && y.kup.data && y.vup.data && y.kvan && (y.q.data || (y.qa.data && y.qup.data && y.qan));
        y.rotate = !(arch == "smollm3" && l % 4 == 3) && (y.local || !muse); if (nemotron || (mamba && !d.i("rope.scaling.finetuned", 1))) y.rotate = false; if (flint) y.rotate = d.list("attention.rope_pattern").at(l) != 0; y.sinks = V("attn_sinks.weight");
        y.experts = d.experts.size() > (size_t)l && d.experts[l].part[0].nc > 0;
        y.lgate = M("inp_gate"); y.lproj = M("proj"); y.lpn = V("post_norm.weight"); d.check(b, {{"layer_output_scale.weight", 1}}); const float* scale = V("layer_output_scale.weight"); y.scale = scale ? *scale : 1;
        if (y.experts) { y.moe.router = M("ffn_gate_inp"); y.moe.bias = V("exp_probs_b.bias"); y.moe.tilt = V("ffn_gate_inp.bias"); y.moe.gb = V("ffn_gate_exps.bias"); y.moe.ub = V("ffn_up_exps.bias"); y.moe.db = V("ffn_down_exps.bias");
            y.moe.sg = M("ffn_gate_shexp"); y.moe.su = M("ffn_up_shexp"); y.moe.sd = M("ffn_down_shexp"); y.moe.shared = y.moe.sd.data; y.moe.sgate = V("ffn_gate_inp_shexp.weight"); const auto sg = d.mats.find(b + "ffn_gate_inp_shexp.weight");
            if (sg != d.mats.end()) { const QMat m = ws->mat(sg->first); made_.push_back(std::make_unique<std::vector<float>>(size_t(m.nc) * kRows)); auto& g = *made_.back(); decode_group(m, 0, g.data()); y.moe.sgate = g.data(); }
            auto limits = [&](const std::string& k) { const float up = (float)d.r(k + "." + std::to_string(l), d.r(k, 0)); return up > 1e-6f ? Limits{before_silu(up), up} : Limits{}; }; y.moe.limits = limits("swiglu_clamp_exp"); y.moe.shared_limits = limits("swiglu_clamp_shexp");
            if (const float* r = V("ffn_gate_inp.scale")) {
                d.check(b, {{"ffn_gate_inp.scale", dim_}});
                made_.push_back(std::make_unique<std::vector<float>>(r, r + dim_)); for (float& x : *made_.back()) x /= std::sqrt((float)dim_);
                y.router = made_.back()->data(); y.en = V("pre_ffw_norm_2.weight"); y.pen = V("post_ffw_norm_2.weight"); y.pdn = V("post_ffw_norm_1.weight"); y.moe.factor = V("ffn_down_exps.scale");
            }
            if (!y.moe.router.data || (y.router && !(y.en && y.pen && y.pdn && y.down.data))) throw std::runtime_error("the model lacks an expert router");
            if (!y.moe.gb != !y.moe.ub) throw std::runtime_error("unsupported layer structure"); }
        y.low = M("ffn_latent_down"); y.high = M("ffn_latent_up"); y.upb = V("ffn_up.bias"); y.downb = V("ffn_down.bias");
        if (y.low.data) { y.up = y.moe.su; y.down = y.moe.sd; y.moe.shared = false; if (!y.high.data || !y.up.data) throw std::runtime_error("unsupported layer structure"); }  // the shared expert keeps the full length
        const bool feeds = y.experts || (y.up.data && y.down.data); if (y.sort == Layer::Nothing) { y.fn = y.an; if (!feeds) throw std::runtime_error("unsupported layer structure"); continue; }
        if (y.sort == Layer::Mamba) {
            y.net.in = M("ssm_in"); y.o = M("ssm_out"); y.net.w = {planes({b + "ssm_conv1d.weight"}), V("ssm_a"), V("ssm_dt.bias"), V("ssm_norm.weight")}; y.net.bias = V("ssm_conv1d.bias"); y.net.skip = V("ssm_d");
            if (!y.net.in.data || !y.o.data || y.net.w.conv.size() != size_t(net_.width()) * 4 || !y.net.w.a || !y.net.w.dt || !y.net.w.norm || !y.net.skip || !(feeds || nemotron)) throw std::runtime_error("unsupported layer structure");
            continue;
        }
        if (y.sort == Layer::Conv) {
            y.into = M("shortconv.in_proj"); y.taps = V("shortconv.conv.weight"); y.o = M("shortconv.out_proj");
            if (y.into.nr != 3 * dim_ || !y.taps || !y.o.data || !(y.experts || (y.up.data && y.down.data))) throw std::runtime_error("unsupported layer structure");
            continue;
        }
        if (y.sort == Layer::Delta) {
            auto either = [&](const char* a, const char* c) { QMat m = M(a); return m.data ? m : M(c); }; auto& N = y.net;
            N.in = either("attn_qkv_gate", "ssm_in"); N.ga = either("ssm_g_a", "attn_gate"); N.gb = M("ssm_g_b"); N.ba = either("ssm_beta_alpha", "ssm_ba"); N.beta = M("ssm_beta"); N.fa = either("ssm_f_a", "ssm_alpha"); N.fb = M("ssm_f_b"); y.o = either("ssm_out", "attn_output");
            N.w = {planes({b + "ssm_conv1d.weight"}), V("ssm_a"), V("ssm_dt.bias"), V("ssm_norm.weight")};
            if (!y.o.data || !(N.in.data || ((y.qkv.data || (y.q.data && y.k.data && y.v.data)) && N.ga.data)) || !(N.ba.data || (N.beta.data && N.fa.data)) || !N.w.a || !N.w.dt || !N.w.norm || !(y.experts || (y.up.data && y.down.data))) throw std::runtime_error("unsupported layer structure");
            continue;
        }
        y.by_head = y.og.data && y.og.nr == (int)align_up(y.heads, kRows); y.paired = y.q.data && !latent_ && y.q.nr == 2 * y.heads * y.key;
        if (!y.o.data || !(latent_ ? compressed : y.qkv.data || (y.q.data && (y.from != l || (y.k.data && (y.v.data || gemma4))))) || !(feeds || nemotron) || (own_ && !(y.lgate.data && y.lproj.data && y.lpn))) throw std::runtime_error("unsupported layer structure");
    }
    if (own_) { d.check("", {{"per_layer_proj_norm.weight", own_}}); own_proj_ = ws->mat("per_layer_model_proj.weight"); const float* w = ws->vec("per_layer_proj_norm.weight"); for (int i = 0; i < own_; i++) own_norm_.push_back(w[i] / std::sqrt(2.0f)); if (d.ngram.dim != layers_ * own_ || d.ngram.rows < d.embed.rows || own_proj_.nr != layers_ * own_) throw std::runtime_error("unsupported embeddings of the layers"); }
    out_norm_ = ws->vec(d.vecs.count("output_norm.weight") ? "output_norm.weight" : "token_embd_norm.weight"); head_ = ws->mat("output.weight");
    if (std::any_of(L_.begin(), L_.end(), [](const Layer& y) { return y.experts; })) {
        const int ne = d.count("expert_count");
        for (int l = 0; l < layers_; l++) if (L_[l].experts && (d.experts[l].part[1].rows != d.experts.back().part[1].rows || L_[l].moe.router.nr != (int)align_up(ne, kRows))) throw std::runtime_error("layers with experts of different number or size are not supported yet");
        for (int64_t k : d.list("expert_used_count")) if (k != d.i("expert_used_count")) throw std::runtime_error("layers with experts of different number or size are not supported yet");
        rule_ = {dim_, ne, d.count("expert_used_count"), d.experts.back().part[1].rows}; for (auto& y : L_) if (y.low.data) rule_.dim = y.high.nc - y.high.pad, rule_.router_dim = dim_; rule_.square = square_; const int64_t gating = d.i("expert_gating_func", arch == "glm4moe" || arch == "step35" || nemotron || (arch == "deepseek2" && vocab == 154880) ? 2 : 1); rule_.sigmoid = gating == 2; rule_.gelu = gelu_;
        rule_.normalize = d.i("expert_weights_norm", arch == "glm4moe" ? 0 : kind.experts_normalised) != 0; if (const double k = d.r("expert_weights_scale", 0)) rule_.scale = (float)k;
        if (oss) { rule_.normalize = true; rule_.shifted = true; rule_.clamp = 7; }  // it weighs only the chosen ones against each other, which comes to the same
        if ((gating > 2 && !(oss && gating == 3)) || d.i("expert_group_count", 1) > 1) throw std::runtime_error("this model's way of choosing experts is not supported yet");
    }
    check_shapes(); recurrent_ = std::any_of(L_.begin(), L_.end(), [](const Layer& L) { return L.sort != Layer::Attention && L.sort != Layer::Nothing; });
    if (draft_ || block_) try { if (block_) join_block(); else join_drafter(); } catch (const std::exception& e) { std::fprintf(stderr, "no guesses: %s\n", e.what()); draft_ = nullptr; block_ = nullptr; L_.resize(layers_); }
    settle_on_card();
}

void Transformer::check_shapes() const {
    const auto& d = ws->dir; const int D = dim_, E = rule_.experts, F = rule_.ff;
    for (int l = 0; l < layers_; l++) {
        const Layer& y = L_[l]; const std::string b = "blk." + std::to_string(l) + "."; const bool net = y.sort == Layer::Delta, mamba = y.sort == Layer::Mamba; const int H = net ? net_.heads : y.heads, hd = net ? net_.dim : latent_ ? hd_ : y.key, Q = H * hd, W = (net ? net_.key_heads : y.kv_heads) * hd, R = d.rows(b + "attn_q_a.weight"), U = d.rows(b + "ffn_up.weight"), S = d.rows(b + "ffn_up_shexp.weight");
        if (net) {
            const int A = d.rows(b + "ssm_g_a.weight"), F1 = d.rows(b + "ssm_f_a.weight"), all = 2 * W + Q;
            d.check(b, {{"attn_q.weight", W, D}, {"attn_v.weight", Q, D}, {"attn_qkv.weight", all, D}, {"attn_qkv_gate.weight", all + Q, D}, {"ssm_in.weight", all + Q, D}, {"ssm_g_a.weight", y.net.gb.data ? A : Q, D}, {"ssm_g_b.weight", Q, A},
                {"ssm_beta_alpha.weight", 2 * H, D}, {"ssm_ba.weight", 2 * H, D}, {"ssm_beta.weight", H, D}, {"ssm_alpha.weight", H, D}, {"ssm_f_a.weight", y.net.fb.data ? F1 : H, D}, {"ssm_f_b.weight", H, F1}, {"ssm_out.weight", D, Q},
                {"ssm_conv1d.weight", int64_t(all) * 4}, {"ssm_a", H}, {"ssm_dt.bias", H}, {"ssm_norm.weight", hd}});
        } else if (mamba) {
            const int in = net_.heads * net_.dim, all = net_.width();
            d.check(b, {{"ssm_in.weight", in + all + net_.heads, D}, {"ssm_out.weight", D, in}, {"ssm_conv1d.weight", int64_t(all) * 4}, {"ssm_conv1d.bias", all}, {"ssm_a", net_.heads}, {"ssm_d", net_.heads}, {"ssm_dt.bias", net_.heads}, {"ssm_norm.weight", in}});
        } else if (y.sort == Layer::Conv) d.check(b, {{"shortconv.in_proj.weight", 3 * D, D}, {"shortconv.conv.weight", int64_t(D) * (reach_ + 1)}, {"shortconv.out_proj.weight", D, D}});
        else if (y.sort == Layer::Attention) d.check(b, {{"attn_q.weight", y.paired ? 2 * Q : Q, D}, {"attn_v.weight", W, D}, {"attn_qkv.weight", Q + 2 * W, D}});
        if (net || y.sort == Layer::Attention) d.check(b, {{"attn_k.weight", W, D}, {"attn_output.weight", D, latent_ && !net ? H * vd_ : Q}, {"attn_gate.weight", y.by_head ? H : Q, D}, {"attn_q_a.weight", R, D}, {"attn_q_b.weight", Q, R}, {"attn_kv_a_mqa.weight", y.key, D},
            {"attn_k_b.weight", H * latent_, hd_ - rope_[0].dims}, {"attn_v_b.weight", H * vd_, latent_}, {"attn_q_a_norm.weight", R}, {"attn_kv_a_norm.weight", latent_}, {"attn_q_norm.weight", y.full_norm ? Q : hd}, {"attn_k_norm.weight", y.full_norm ? W : hd}, {"attn_sinks.weight", H},
            {"attn_q.bias", Q}, {"attn_k.bias", W}, {"attn_v.bias", W}, {"attn_output.bias", D}, {"attn_qkv.bias", Q + 2 * W}});
        d.check(b, {{"attn_norm.weight", D}, {"post_attention_norm.weight", D}, {"ffn_norm.weight", D}, {"post_ffw_norm.weight", D},
            {"ffn_gate.weight", U, D}, {"ffn_up.weight", U, D}, {"ffn_down.weight", D, y.gate.data || square_ ? U : U / 2}, {"ffn_up.bias", U}, {"ffn_down.bias", D}, {"ffn_latent_down.weight", rule_.dim, D}, {"ffn_latent_up.weight", D, rule_.dim}, {"inp_gate.weight", own_, D}, {"proj.weight", D, own_}, {"post_norm.weight", D}});
        if (!y.experts) continue;
        d.check(b, {{"ffn_gate_inp.weight", E, D}, {"exp_probs_b.bias", E}, {"ffn_gate_shexp.weight", S, D}, {"ffn_up_shexp.weight", S, D}, {"ffn_down_shexp.weight", D, S}, {"ffn_gate_inp_shexp.weight", 1, D}, {"ffn_gate_inp.bias", E}, {"ffn_down_exps.scale", E},
            {"ffn_gate_exps.bias", int64_t(E) * F}, {"ffn_up_exps.bias", int64_t(E) * F}, {"ffn_down_exps.bias", int64_t(E) * rule_.dim}, {"pre_ffw_norm_2.weight", D}, {"post_ffw_norm_1.weight", D}, {"post_ffw_norm_2.weight", D}}); if (!d.experts[l].part[0].rows != square_ || (rule_.router_dim && !y.low.data)) throw std::runtime_error("unsupported layer structure"); d.check_experts(l, rule_.dim, F);
    }
    d.check("", {{"output_norm.weight", D}, {"token_embd_norm.weight", D}, {"output.weight", d.rows("output.weight"), D}, {"per_layer_model_proj.weight", int64_t(layers_) * own_, D}}); if (rule_.top_k > E) throw std::runtime_error("unsupported model shape");
}

uint64_t Transformer::state_bytes() const { uint64_t n = uint64_t(slots()) * 4; for (auto [width, reach] : pasts_) n += Recent::bytes(width, reach); for (int l = 0; l < layers_; l++) n += L_[l].sort == Layer::Delta || L_[l].sort == Layer::Mamba ? DeltaState::bytes(net_) : uint64_t(ring(L_[l])) * remembered(l); if (block_) n += uint64_t(align_up(block_->window + opt.max_batch, 64)) * block_->kv_heads * block_->key * 4 * block_->layers.size(); return n; }
std::unique_ptr<State> Transformer::new_state(const std::string& kv_path, const Vault& v) {
    auto s = std::make_unique<TransformerState>(); s->capacity = capacity_;
    for (int l = 0; l < layers_; l++) {
        const Layer& L = L_[l]; const int64_t r = ring(L); s->ring.push_back(r); if (L.sort == Layer::Delta || L.sort == Layer::Mamba) s->lin.emplace_back(net_);
        for (auto* b : {&s->k, &s->v}) { b->emplace_back(L.from != l || (b == &s->v && latent_) ? 0 : size_t(r) * L.kv_heads * (b == &s->k ? L.key : L.value) * 2); auto& x = b->back(); touch(x); }
    }
    for (int l = 0; l < layers_; l++) for (auto* b : {&s->k[l], &s->v[l]}) for (int g = 0; g < L_[l].kv_heads && b->n; g++) {  // until the conversation needs it, it holds experts
        const size_t each = size_t(b == &s->k[l] ? L_[l].key : L_[l].value) * 2, all = each * s->ring[l]; uint8_t* at = b->p + g * all; const size_t skip = align_up(reinterpret_cast<uintptr_t>(at), kPage) - reinterpret_cast<uintptr_t>(at);
        s->parts.push_back({{}, at, each, s->ring[l]}); if (skip < all) s->parts.back().rest.lend(ws, at + skip, all - skip);
    }
    if (block_) for (size_t l = layers_; l < L_.size(); l++) { const Layer& L = L_[l]; s->ring.push_back(ring(L)); for (auto* b : {&s->k, &s->v}) { b->emplace_back(size_t(ring(L)) * L.kv_heads * L.key * 2); touch(b->back()); } }
    for (auto [width, reach] : pasts_) s->conv.emplace_back(width, reach);
    s->slots = slots(); if (!kv_path.empty()) { s->file.open_rw(kv_path + ".kv"); s->units = std::make_unique<Units>(v, ".kv"); s->sums.assign(s->slots, 0); }
    return s;
}

float Transformer::sharpness(int64_t pos) const { return temper_ == 0 ? attn_scale_ : attn_scale_ * float(1 + temper_ * std::log(1.0 + double(pos / temper_len_))); }
void Transformer::rotate(float* x, int h, const float* cs) const {
    const float* sn = cs + h;
    if (pairs_) for (int i = 0; i < h; i++) { const float a = x[2 * i], b = x[2 * i + 1]; x[2 * i] = a * cs[i] - b * sn[i]; x[2 * i + 1] = a * sn[i] + b * cs[i]; }
    else for (int i = 0; i < h; i++) { const float a = x[i], b = x[i + h]; x[i] = a * cs[i] - b * sn[i]; x[i + h] = a * sn[i] + b * cs[i]; }
}

void Transformer::attention(TransformerState& s, int il, int64_t P, const float* x, int n, float* y) {
    if (L_[il].sort == Layer::Delta) { linear(s, il, P, x, n, y); return; }
    if (L_[il].sort == Layer::Mamba) { mamba(s, il, P, x, n, y); return; }
    if (L_[il].sort == Layer::Conv) { convolution(s, il, x, n, y); return; }
    if (latent_) { latent_attention(s, il, P, x, n, y); return; }
    const Layer& L = L_[il]; const bool own = L.from == il; const int H = L.heads, G = own ? L.kv_heads : 0, hd = L.key, Q = H * hd, W = G * hd;
    float *q = scratch(S_QX, size_t(n) * Q), *k = scratch(S_KX, size_t(n) * W), *v = scratch(S_VX, size_t(n) * W), *o = scratch(S_O, size_t(n) * Q), *gates = nullptr;
    if (L.qkv.data) {
        const size_t st = L.qkv.nr; float* f = scratch(S_QKV, n * st); mm(L.qkv, x, dim_, n, f, st);
        for (int t = 0; t < n; t++) { float* a = f + t * st; if (L.qkvb) for (int i = 0; i < Q + 2 * W; i++) a[i] += L.qkvb[i]; std::memcpy(q + size_t(t) * Q, a, Q * 4); std::memcpy(k + size_t(t) * W, a + Q, W * 4); std::memcpy(v + size_t(t) * W, a + Q + W, W * 4); }
    } else {
        if (!L.paired) mm(L.q, x, dim_, n, q, Q);
        else { gates = scratch(S_QKV, size_t(n) * 2 * Q); mm(L.q, x, dim_, n, gates, 2 * Q); for (int t = 0; t < n; t++) for (int h = 0; h < H; h++) std::memcpy(q + (size_t(t) * H + h) * hd, gates + (size_t(t) * H + h) * 2 * hd, hd * 4); }
        if (own) mm(L.k, x, dim_, n, k, W);
        if (own && L.v.data) mm(L.v, x, dim_, n, v, W); else if (own) std::memcpy(v, k, size_t(n) * W * 4);
    }
    const int64_t ring = s.ring[il]; uint16_t *kr = s.k[il].as<uint16_t>(), *vr = s.v[il].as<uint16_t>(); const int half = rope_[L.local].dims / 2;
    pool.split(n, [&](int a, int e) { for (int t = a; t < e; t++) {
        float *qt = q + size_t(t) * Q, *kt = k + size_t(t) * W, *vt = v + size_t(t) * W; const float* turned = angles(L, P - s.len() + t);
        if (L.qb) for (int i = 0; i < Q; i++) qt[i] += L.qb[i];
        if (L.kb) for (int i = 0; i < W; i++) kt[i] += L.kb[i];
        if (L.vb) for (int i = 0; i < W; i++) vt[i] += L.vb[i];
        if (L.full_norm) { K.rms_norm(qt, L.qn, Q, eps_, qt); K.rms_norm(kt, L.kn, W, eps_, kt); }
        auto turn = [&](float* p, const float* w) {
            if (L.full_norm) w = nullptr;
            if (w && !norm_last_) K.rms_norm(p, w, hd, eps_, p);
            if (L.rotate) rotate(p, half, turned);
            if (w && norm_last_) K.rms_norm(p, w, hd, eps_, p);
        };
        const float sharp = sharpness(P + t); for (int h = 0; h < H; h++) { float* p = qt + h * hd; turn(p, L.qn); for (int i = 0; i < hd; i++) p[i] *= sharp; }
        const int64_t slot = (P + t) % ring;
        for (int g = 0; g < G; g++) {
            float* p = kt + g * hd; turn(p, L.kn); if (norm_values_) K.rms_norm(vt + g * hd, ones_.data(), hd, eps_, vt + g * hd);
            K.to_half(p, kr + (g * ring + slot) * hd, hd); K.to_half(vt + g * hd, vr + (g * ring + slot) * hd, hd);
        }
    } });
    look(s, il, P, q, n, o);
    if (gates) pool.split(n, [&](int a, int e) { for (int i = a * H; i < e * H; i++) K.sigmoid_mul(o + size_t(i) * hd, gates + size_t(i) * 2 * hd + hd, hd); });
    if (L.by_head) { const int st = L.og.nr; float* g = scratch(S_GATE, size_t(n) * st); mm(L.og, x, dim_, n, g, st); for (int t = 0; t < n; t++) for (int h = 0; h < H; h++) { const float pass = sigmoid(g[size_t(t) * st + h]); float* p = o + (size_t(t) * H + h) * hd; for (int i = 0; i < hd; i++) p[i] *= pass; } }
    else if (L.og.data) { mm(L.og, x, dim_, n, q, Q); pool.split(n, [&](int a, int e) { K.sigmoid_mul(o + size_t(a) * Q, q + size_t(a) * Q, (e - a) * Q); }); }
    mm(L.o, o, Q, n, y, dim_); if (L.ob) for (int t = 0; t < n; t++) for (int i = 0; i < dim_; i++) y[size_t(t) * dim_ + i] += L.ob[i];
}

// Every channel is a weighted sum of the latest few tokens, gated on its way in and on its way out.
void Transformer::convolution(TransformerState& s, int il, const float* x, int n, float* y) {
    const Layer& L = L_[il]; const int D = dim_, R = reach_ + 1; Recent& past = s.conv[L.slot]; const size_t st = size_t(3) * D;
    float *f = scratch(S_QKV, n * st), *o = scratch(S_O, size_t(n) * D); mm(L.into, x, D, n, f, st); past.settle(0);
    pool.split(n, [&](int a, int e) { for (int t = a; t < e; t++) { float *in = f + t * st, *v = in + 2 * D; for (int i = 0; i < D; i++) v[i] *= in[i]; } });
    pool.split(n, [&](int a, int e) { for (int t = a; t < e; t++) {
        float* to = o + size_t(t) * D; const float* pass = f + t * st + D; std::fill(to, to + D, 0.0f);
        for (int k = 0; k < R; k++) { const int from = t - reach_ + k; const float *v = from < 0 ? past.before(-from) : f + from * st + 2 * D, *w = L.taps + k; for (int i = 0; i < D; i++) to[i] += v[i] * w[i * R]; }
        for (int i = 0; i < D; i++) to[i] *= pass[i];
    } });
    past.add(f + 2 * D, st, n); mm(L.o, o, D, n, y, D);
}

void Transformer::linear(TransformerState& s, int il, int64_t P, const float* x, int n, float* y) {
    const Layer& L = L_[il]; const auto& N = L.net; const int d = net_.dim, H = net_.heads, G = net_.key_heads, R = H / G, W = net_.width(), Q = H * d, all = W + Q, bs = N.ba.data ? N.ba.nr : (int)align_up(H, 16) + (int)align_up(H * net_.paces(), 16), bp = N.ba.data ? H : (int)align_up(H, 16);
    float *f = scratch(S_QKV, size_t(n) * all), *b = scratch(S_BP, size_t(n) * bs), *o = scratch(S_O, size_t(n) * Q);
    auto run = [&](const QMat& a, const QMat& c, float* out, int step) { if (!c.data) { mm(a, x, dim_, n, out, step); return; } float* low = scratch(S_LOW, size_t(n) * a.nr); mm(a, x, dim_, n, low, a.nr); mm(c, low, a.nr, n, out, step); };
    if (N.in.data) mm(N.in, x, dim_, n, f, all);
    else { if (L.qkv.data) mm(L.qkv, x, dim_, n, f, all); else { mm(L.q, x, dim_, n, f, all); mm(L.k, x, dim_, n, f + G * d, all); mm(L.v, x, dim_, n, f + 2 * G * d, all); } run(N.ga, N.gb, f + W, all); }
    if (N.ba.data) mm(N.ba, x, dim_, n, b, bs); else { mm(N.beta, x, dim_, n, b, bs); run(N.fa, N.fb, b + bp, bs); }
    if (net_.grouped) pool.split(n, [&](int a, int e) {  // everything of one key head stands together
        std::vector<float> c(std::max(all, bs)); const int one = 2 * (1 + R) * d;
        for (int t = a; t < e; t++) {
            float *p = f + size_t(t) * all, *q = b + size_t(t) * bs;
            if (N.in.data) { std::memcpy(c.data(), p, size_t(all) * 4); for (int g = 0; g < G; g++) { const float* i = &c[size_t(g) * one]; std::memcpy(p + g * d, i, d * 4); std::memcpy(p + (G + g) * d, i + d, d * 4); std::memcpy(p + (2 * G + g * R) * d, i + 2 * d, R * d * 4); std::memcpy(p + W + g * R * d, i + (2 + R) * d, R * d * 4); } }
            if (N.ba.data) { std::memcpy(c.data(), q, size_t(2 * H) * 4); for (int h = 0; h < H; h++) { q[h] = c[h / R * 2 * R + h % R]; q[H + h] = c[h / R * 2 * R + R + h % R]; } }
        }
    });
    delta_net(net_, N.w, s.lin[L.slot], P, n, {f, size_t(all), b, size_t(bs), b + bp, size_t(bs), f + W, size_t(all)}, o); mm(L.o, o, Q, n, y, dim_);
}

// Keys and values share one short vector per token, which is all that is remembered. The queries are brought into its
// space instead, and what they gather there is expanded once per head.
void Transformer::latent_attention(TransformerState& s, int il, int64_t P, const float* x, int n, float* y) {
    const Layer& L = L_[il]; const int H = L.heads, C = latent_, W = L.key, rot = rope_[0].dims, plain = hd_ - rot, half = rot / 2; const int64_t ring = s.ring[il]; uint16_t* kr = s.k[il].as<uint16_t>();
    float *q = scratch(S_QX, size_t(n) * H * hd_), *k = scratch(S_KX, size_t(n) * L.kva.nr), *z = scratch(S_VX, size_t(n) * H * W), *o = scratch(S_O, size_t(n) * H * std::max(W, vd_));
    if (L.q.data) mm(L.q, x, dim_, n, q, size_t(H) * hd_);
    else {
        const size_t R = L.qa.nr; float* a = scratch(S_QKV, n * R); mm(L.qa, x, dim_, n, a, R);
        pool.split(n, [&](int b, int e) { for (int t = b; t < e; t++) K.rms_norm(a + t * R, L.qan, (int)R, eps_, a + t * R); }); mm(L.qup, a, R, n, q, size_t(H) * hd_);
    }
    mm(L.kva, x, dim_, n, k, L.kva.nr); mm_heads(L.kup, H, q, size_t(H) * hd_, hd_, n, z, size_t(H) * W, W);
    pool.split(n, [&](int a, int e) { for (int t = a; t < e; t++) {
        const float* turned = angles(L, P - s.len() + t); float* kt = k + size_t(t) * L.kva.nr; K.rms_norm(kt, L.kvan, C, eps_, kt); if (rot) rotate(kt + C, half, turned); K.to_half(kt, kr + ((P + t) % ring) * W, W);
        const float sharp = sharpness(P + t); for (int h = 0; h < H; h++) { float* p = z + (size_t(t) * H + h) * W; if (rot) { std::memcpy(p + C, q + (size_t(t) * H + h) * hd_ + plain, rot * 4); rotate(p + C, half, turned); } for (int i = 0; i < W; i++) p[i] *= sharp; }
    } });
    look(s, il, P, z, n, o); mm_heads(L.vup, H, o, size_t(H) * W, W, n, q, size_t(H) * vd_, vd_); mm(L.o, q, size_t(H) * vd_, n, y, dim_);
}

// Softmax attention of n tokens' queries (one per head, already scaled) over everything each of them may see.
void Transformer::look(const TransformerState& s, int il, int64_t P, const float* q, int n, float* o, const Adjust& adjust) {
    const Layer& L = L_[il]; const bool nothing = L.sinks || adjust; const int H = L.heads, G = L.kv_heads, R = H / G, kd = L.key, vd = L.value; const int64_t ring = s.ring[L.from], win = window(L); const uint16_t *kr = s.k[L.from].as<uint16_t>(), *vr = latent_ ? kr : s.v[L.from].as<uint16_t>();
    // Tiles of one kv head and a few tokens. Everything is aligned to positions, so a token's result does not depend on the tile it is in.
    const int64_t most = std::min<int64_t>(P + n, win) + 32; const int tt = (int)std::clamp<int64_t>((int64_t(1) << 19) / (R * most), 1, 16), tiles = (n + tt - 1) / tt;
    const size_t per = size_t(tt) * R * (most + tt + kd + vd); float* tb = scratch(S_THREAD, per * pool.size()); std::atomic<int> next{0};
    pool.share([&](int th) {
        for (int j; (j = next.fetch_add(1)) < tiles * G;) {
            const int g = j % G, t0 = j / G * tt, t1 = std::min(n, t0 + tt), m = (t1 - t0) * R; float *qb = tb + per * th, *out = qb + size_t(m) * kd, *p = out + size_t(m) * vd;
            const int64_t first = L.open ? s.block.from : 0, A = std::max(first, P + t0 - win + 1) & ~int64_t(7), E = P + (L.open ? n : t1), E8 = (E + 7) & ~int64_t(7), w = E8 - A + (nothing ? 8 : 0);
            for (int t = t0; t < t1; t++) std::memcpy(qb + size_t(t - t0) * R * kd, q + (size_t(t) * H + size_t(g) * R) * kd, size_t(R) * kd * 4);
            for (int64_t a = A; a < E;) { const int64_t sl = a % ring, c = std::min(E - a, ring - sl); K.half_scores(qb, kd, m, kd, kr + (g * ring + sl) * kd, (int)c, p + (a - A), w); a += c; }
            for (int i = 0; i < m; i++) {
                const int64_t t = P + t0 + i / R, lo = std::max(first, t - win + 1) - A, hi = (L.open ? P + n : t + 1) - A; float* r = p + i * w;
                if (attn_cap_ > 0) for (int64_t u = lo; u < hi; u++) r[u] = attn_cap_ * std::tanh(r[u] / attn_cap_);
                std::fill(r, r + lo, 0.0f); std::fill(r + hi, r + w, 0.0f); if (L.sinks) r[hi] = L.sinks[g * R + i % R]; else if (adjust) r[hi] = adjust(t0 + i / R, g * R + i % R, r + lo, int(hi - lo));
                K.softmax(r + lo, int(hi - lo) + nothing); if (nothing) r[hi] = 0;
            }
            std::memset(out, 0, size_t(m) * vd * 4);
            for (int64_t a = A; a < E8; a += 8) { const uint16_t* row[8]; for (int l = 0; l < 8; l++) row[l] = vr + (g * ring + (a + l) % ring) * vd; K.half_mix(p + (a - A), w, m, row, 8, vd, out, vd); }
            for (int t = t0; t < t1; t++) std::memcpy(o + (size_t(t) * H + size_t(g) * R) * vd, out + size_t(t - t0) * R * vd, size_t(R) * vd * 4);
        }
    });
}

// What each layer adds of its own for a token: out[token][layer][own_].
void Transformer::own_embeddings(const uint64_t* tokens, const float* x, int n, float* out) {
    const size_t W = size_t(layers_) * own_; const float grow = std::sqrt(own_ / 2.0f), eps = eps_ * float(dim_); float* rows = scratch(S_ROWS, size_t(std::min(n, kChunk)) * W);
    for (int a = 0; a < n; a += kChunk) {
        const int m = std::min(kChunk, n - a); float* o = out + a * W; ws->read_rows(ws->dir.ngram, ws->file(), tokens + a, m, rows, W); mm(own_proj_, x + size_t(a) * dim_, dim_, m, o, W);
        pool.split(m, [&](int b, int e) { for (int t = b; t < e; t++) { for (int l = 0; l < layers_; l++) K.rms_norm(o + t * W + size_t(l) * own_, own_norm_.data(), own_, eps, o + t * W + size_t(l) * own_); K.add_scaled(o + t * W, rows + t * W, grow, (int)W); } });
    }
}

void Transformer::feed_forward(const Layer& L, const float* x, int n, float* y) {
    if (square_) {
        const int F = L.up.nr; float* u = scratch(S_UP, size_t(n) * F); mm(L.up, x, dim_, n, u, F);
        pool.split(n, [&](int a, int e) { for (int t = a; t < e; t++) { float* p = u + size_t(t) * F; if (L.upb) K.add_scaled(p, L.upb, 1, F); for (int i = 0; i < F; i++) { const float v = std::max(p[i], 0.0f); p[i] = v * v; } } });
        mm(L.down, u, F, n, y, dim_); if (L.downb) for (int t = 0; t < n; t++) K.add_scaled(y + size_t(t) * dim_, L.downb, 1, dim_);
        return;
    }
    const int U = L.up.nr, F = L.gate.data ? U : U / 2; float *u = scratch(S_UP, size_t(n) * U), *g = L.gate.data ? scratch(S_GATE, size_t(n) * U) : u;
    mm(L.up, x, dim_, n, u, U); if (L.gate.data) mm(L.gate, x, dim_, n, g, U);
    const int parts = erf_ && n < pool.size() ? 8 : 1, W = (int)align_up(F / parts, 16);  // GELU as it is defined, not its usual approximation, takes long enough to be shared for a few tokens too
    if (erf_) pool.split(n * parts, [&](int a, int e) { for (int j = a; j < e; j++) { const int c = j % parts * W, m = parts == 1 ? F : std::min(W, F - c); float* p = g + size_t(j / parts) * U + c; const float* q = L.gate.data ? u + size_t(j / parts) * U + c : p + F; for (int i = 0; i < m; i++) p[i] *= 0.5f * (1 + std::erf(p[i] * 0.70710678f)) * q[i]; } });
    else pool.split(n, [&](int a, int e) { for (int t = a; t < e; t++) { float* p = g + size_t(t) * U; const float* q = L.gate.data ? u + size_t(t) * U : p + F; gelu_ ? K.gelu_mul(p, q, F) : K.silu_mul(p, q, F); } });
    mm(L.down, g, U, n, y, dim_);
}

void Transformer::forward(State& base, const int* tokens, int n, float* logits, int n_logits) {
    auto& s = static_cast<TransformerState&>(base);
    if (n < 1 || n > opt.max_batch) throw std::runtime_error("bad batch size");
    meet(s); const auto busy = ws->pass();
    if (n_logits > std::min(n, kChunk)) throw std::runtime_error("too many logits requested at once");
    for (int t = 0; t < n; t++) if (tokens[t] < 0 || (uint64_t)tokens[t] >= ws->dir.embed.rows) throw std::runtime_error("token id out of range");
    if (!s.fresh.empty()) accept(s, (int)s.fresh.size());
    const int64_t P = s.len(); const int D = dim_; s.reach(P + n);
    double t0 = now_s(); auto lap = [&](double& a) { double t = now_s(); a += t - t0; t0 = t; };
    for (Rope* r = rope_; r < rope_ + (window_ > 0 ? 2 : 1); r++) {
        const int half = r->dims / 2; r->at.resize(size_t(opt.max_batch) * r->dims);
        pool.split(n, [&](int a, int e) { for (int t = a; t < e; t++) { float* c = r->at.data() + size_t(t) * r->dims; for (int i = 0; i < half; i++) { const double w = double(P + t) * r->freq[i]; c[i] = rope_mag_ * (float)std::cos(w); c[half + i] = rope_mag_ * (float)std::sin(w); } } });
    }
    float *all = scratch(S_X, size_t(n) * D), *mid = scratch(S_MID, size_t(n) * D), *y = scratch(S_Y, size_t(n) * D), *xn = scratch(S_N, size_t(kChunk) * D);
    std::vector<uint64_t> r(tokens, tokens + n);
    ws->read_rows(ws->dir.embed, ws->file(), r.data(), n, all, D); if (embed_scale_ != 1) for (size_t i = 0; i < size_t(n) * D; i++) all[i] *= embed_scale_;
    float* own = own_ ? scratch(S_OWN, size_t(n) * layers_ * own_) : nullptr; if (own) own_embeddings(r.data(), all, n, own);
    lap(time.embed);
    auto norm = [&](const float* w, const float* from, int m, float* to, float eps) { if (w) pool.split(m, [&](int a, int e) { for (int t = a; t < e; t++) K.rms_norm(from + size_t(t) * D, w, D, eps, to + size_t(t) * D); }); else if (from != to) std::memcpy(to, from, size_t(m) * D * 4); };
    auto add = [&](float* res, float* z, const float* post, int m) { if (post) norm(post, z, m, z, post_eps_); for (int t = 0; t < m; t++) K.add_scaled(res + size_t(t) * D, z + size_t(t) * D, residual_scale_, D); };
    auto finish = [&](const Layer& L, int l, int a, int m) {  // tokens a..a+m, at the end of a layer
        float* res = all + size_t(a) * D;
        if (own) {
            float *g = scratch(S_GATE, size_t(m) * own_), *z = y + size_t(a) * D; mm(L.lgate, res, D, m, g, own_);
            pool.split(m, [&](int b, int e) { for (int t = b; t < e; t++) K.gelu_mul(g + size_t(t) * own_, own + (size_t(a + t) * layers_ + l) * own_, own_); }); mm(L.lproj, g, own_, m, z, D); add(res, z, L.lpn, m);
        }
        if (L.scale != 1) for (size_t i = 0; i < size_t(m) * D; i++) res[i] *= L.scale;
    };
    if (embed_norm_) norm(ones_.data(), all, n, all, eps_);
    if (on_card_) card_meets(s, n);
    s.midway = recurrent_ || (n > kPart && overwrites(s, P + n));
    bool made = false;  // the logits, by the card
    const bool either = card_reads() && n > with_experts_, there = either && !(n < Reading::kLong ? reading.slower() : reading.here(n)); const double began = now_s();
    struct Done { Transformer* m; int n; ~Done() { if (m) m->has_read(n); } } done{there ? this : nullptr, n};
    for (int l = 0; l < layers_; l++) {
        const auto read = [&] { if (block_ && l < layers_) { read_block(s, l, P, all, n); lap(time.draft); } }; read();
        bool half = false; while (on_card_ && l < layers_ && (!L_[l].experts || n <= with_experts_ || there)) { const int from = l; l = run_on_card(s, l, n, all, own, nullptr, logits, n_logits, half, made, there); lap(time.attn); if (l == from) break; read(); }
        if (l == layers_) break;
        const Layer& L = L_[l]; enter(l); t0 = now_s();
        for (int a = 0; a < n; a += kChunk) {
            const int m = std::min(kChunk, n - a); float *res = all + size_t(a) * D, *z = y + size_t(a) * D;
            if (!a && L.experts && foresee(l, n)) { norm(L.router ? L.router : L.fn, spread(S_SPREAD, all, D, n, m), m, mid, eps_); expect(rule_, L.moe, l, mid, m, n)(); }
            if (!a && L.experts && on_card_) { run_on_card(s, l, n, all, own, L.router ? scratch(S_SIDE, size_t(n) * D) : nullptr, nullptr, 0, half, made); lap(time.attn); }
            if (L.sort != Layer::Nothing && !half) { norm(L.an, res, m, xn, eps_); attention(s, l, P + a, xn, m, z); add(res, z, L.pan, m); lap(time.attn); }
            if (!L.experts && !L.up.data) continue;  // nothing follows the attention
            if (L.router) { float* d = scratch(S_SIDE, size_t(n) * D) + size_t(a) * D; if (!half) { norm(L.fn, res, m, xn, eps_); feed_forward(L, xn, m, d); norm(L.pdn, d, m, d, post_eps_); } norm(L.router, res, m, scratch(S_ROUTE, size_t(n) * D) + size_t(a) * D, eps_); }
            if (L.experts) { norm(L.router ? L.en : L.fn, res, m, mid + size_t(a) * D, eps_); continue; }
            norm(L.fn, res, m, xn, eps_); feed_forward(L, xn, m, z); add(res, z, L.pfn, m); finish(L, l, a, m); lap(time.moe);
        }
        if (!L.experts) continue;
        if (L.low.data) {
            const int S = rule_.dim; float *in = scratch(S_SHORT, size_t(n) * S), *out = scratch(S_SHORTY, size_t(n) * S), *side = scratch(S_SIDE, size_t(kChunk) * D);
            for (int a = 0; a < n; a += kChunk) mm(L.low, mid + size_t(a) * D, D, std::min(kChunk, n - a), in + size_t(a) * S, S);
            moe(rule_, L.moe, l, in, n, out, mid);
            for (int a = 0; a < n; a += kChunk) { const int m = std::min(kChunk, n - a); float* z = y + size_t(a) * D; mm(L.high, out + size_t(a) * S, S, m, z, D); feed_forward(L, mid + size_t(a) * D, m, side); K.add_scaled(z, side, 1, m * D); }
        } else moe(rule_, L.moe, l, mid, n, y, L.router ? scratch(S_ROUTE, size_t(n) * D) : nullptr);
        if (L.router) { norm(L.pen, y, n, y, post_eps_); K.add_scaled(y, scratch(S_SIDE, size_t(n) * D), 1, n * D); }
        add(all, y, L.pfn, n); for (int a = 0; a < n; a += kChunk) finish(L, l, a, std::min(kChunk, n - a));
        lap(time.moe);
    }
    s.late.clear();
    if (n_logits > 0) {
        if (!made || draft_) norm(out_norm_, all + size_t(n - n_logits) * D, n_logits, xn, eps_);
        if (draft_) s.late.assign(xn, xn + size_t(n_logits) * D);
        if (!made) words(xn, n_logits, logits);
        if (logit_scale_ != 1 || final_cap_ > 0) pool.split(n_logits * head_.groups(), [&](int a, int e) { for (size_t i = size_t(a) * kRows; i < size_t(e) * kRows; i++) { logits[i] *= logit_scale_; if (final_cap_ > 0) logits[i] = final_cap_ * std::tanh(logits[i] / final_cap_); } });
        lap(time.head);
    }
    card_sound(); s.midway = false; s.fresh.assign(tokens, tokens + n); for (int t = 0; t < n && !there; t++) ws->tick();
    if (either && n >= Reading::kLong) reading.add(!there, n, now_s() - began);
}
void Transformer::accept(State& base, int n) {
    auto& s = static_cast<TransformerState&>(base); const int m = (int)s.fresh.size(), drop = m - n;
    if (n < 0 || drop < 0 || (drop && !(s.lin.empty() && s.conv.empty()) && (m > kChunk || drop > kUndo)) || (drop > kPart && overwrites(s, s.len() + m))) throw std::runtime_error("cannot step back that far");
    if (draft_ && n) { const int64_t have = int64_t(s.late.size() / dim_), row = have - drop - 1; if (row >= 0) s.last.assign(s.late.begin() + row * dim_, s.late.begin() + (row + 1) * dim_); else s.last.clear(); }  // of a token whose vector is not there nothing is guessed
    if (m) for (auto& l : s.lin) l.conv.settle(drop);
    for (auto& c : s.conv) c.settle(drop);
    s.tokens.insert(s.tokens.end(), s.fresh.begin(), s.fresh.begin() + n); s.fresh.clear(); s.mem_len = std::min(s.len(), capacity_);
}

// Copies tokens [a, b) between memory and the file. Sliding-window layers only hold the latest ones. known: what is read has checksums already
void Transformer::records(TransformerState& s, int64_t a, int64_t b, bool write, bool known) {
    const int64_t slots = s.slots, len = b; Buffer buf(record_ * 64); std::atomic<bool> bad{false}; const auto sum = [&](uint64_t unit, const uint8_t* r) { const uint32_t is = short_sum(r, record_), was = std::exchange(s.sums[unit], is); if (known && is != was) bad = true; };
    while (a < b) {
        const int m = (int)std::min<int64_t>({b - a, 64, slots - a % slots}); if (!write) s.file.read_at(buf.p, record_ * m, uint64_t(a % slots) * record_);
        pool.split(m, [&](int t0, int t1) { for (int t = t0; t < t1; t++) {
            uint8_t *const r0 = buf.p + record_ * t, *p = r0; const uint64_t unit = uint64_t(a % slots) + t; if (!write && record_) { s.units->open(unit, r0, record_); sum(unit, r0); }
            for (int l = 0; l < layers_; l++) for (auto* x : {&s.k[l], &s.v[l]}) for (int g = 0; g < L_[l].kv_heads && x->n; g++) {
                const int64_t r = s.ring[l], w = x == &s.k[l] ? L_[l].key : L_[l].value; uint16_t* at = x->as<uint16_t>() + (g * r + (a + t) % r) * w;
                if (write) std::memcpy(p, at, w * 2); else if (a + t >= len - r) std::memcpy(at, p, w * 2);
                p += w * 2;
            }
            if (write && record_) { sum(unit, r0); s.units->seal(unit, r0, r0, record_); }
        } });
        if (write) s.file.write_at(buf.p, record_ * m, uint64_t(a % slots) * record_);
        if (bad) throw Spoiled("the attention memory on disk is damaged");
        a += m;
    }
}
void Transformer::save(State& base, const std::string& path, const Vault& v) {
    auto& s = static_cast<TransformerState&>(base); if (!s.file.is_open()) throw std::runtime_error("this conversation has no files to be saved in");
    if (s.midway) throw std::runtime_error("a pass of this conversation ended in the middle");
    if (!s.fresh.empty()) accept(s, (int)s.fresh.size());
    const int64_t len = s.len(); if (s.before_eviction && len > s.slots) s.before_eviction(len - s.slots + capacity_);
    records(s, std::max(s.stored, std::max<int64_t>(0, len - capacity_)), len, true); s.file.sync(); s.stored = len;
    StateOut o(path, v); o.one(kMagic); o.one(ws->mark()); o.one(s.slots); o.one(record_); o.vec(s.tokens); for (auto& l : s.lin) { l.close(K, net_, len); l.file(o, net_, len); } for (auto& c : s.conv) c.file(o);
    std::vector<uint32_t> sums; if (record_) for (int64_t t = std::max<int64_t>(0, len - capacity_); t < len; t++) sums.push_back(s.sums[t % s.slots]);
    o.done(sums);
}
void Transformer::load(State& base, const std::string& path, const Vault& v) {
    auto& s = static_cast<TransformerState&>(base); StateIn i(path, v, kMagic, ws->mark(), kOlder, ws->file().size()); s.slots = i.one<int64_t>();
    if ((s.slots != slots() && s.slots != (int64_t)align_up(capacity_ + full_batch_, 64)) || i.one<uint64_t>() != record_) throw std::runtime_error("the conversation was saved with a different context size");
    if (i.older) { const uint64_t n = i.one<uint64_t>(), notes = i.one<uint64_t>(); i.vec(s.tokens, n); i.vec(s.older_notes, notes); } else i.vec(s.tokens);
    for (auto& l : s.lin) l.file(i, net_, s.len());
    for (auto& c : s.conv) c.file(i);
    i.done(); s.mem_len = std::min(s.len(), capacity_); s.stored = s.block.from = s.len(); const int64_t from = s.len() - s.mem_len; s.sums.assign(s.slots, 0);
    const auto sums = i.more(); if (!sums.empty() && (int64_t)sums.size() != s.mem_len) throw std::runtime_error("saved conversation is damaged"); for (size_t t = 0; t < sums.size(); t++) s.sums[(from + t) % s.slots] = sums[t];
    s.reach(s.len()); records(s, from, s.len(), false, !sums.empty());
}

}  // namespace mk
