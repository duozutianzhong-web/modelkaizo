// DFlash2 draft model: guesses the next few tokens in one pass, from the main model's inner states. Guesses are always
// checked by the main model, so they change the speed and never the output.
#pragma once
#include "gguf.h"
#include "model.h"

namespace mk {

class Draft {
public:
    Draft(Model& m, const std::string& gguf);
    uint64_t bytes() const { return bytes_; }
    int block() const { return block_; }
    std::unique_ptr<DraftState> new_state() const;
    // forward() reports the input of each tapped layer, then the batch is summarised; accept() stores what was kept.
    int tap(int layer) const { for (size_t i = 0; i < taps_.size(); i++) if (taps_[i] == layer) return (int)i; return -1; }
    void feed(DraftState& s, int tap, const float* res, int n);
    void finish(DraftState& s, int n);
    void store(DraftState& s, int64_t pos, int n);
    // Guesses what follows `anchor`, the token at position pos. Stops where the running confidence falls below p_min.
    std::vector<int> propose(DraftState& s, int64_t pos, int anchor, int most, double p_min);

private:
    struct Layer { QMat q, k, v, o, up, gate, down, aconv, fconv; const float *an, *fn, *qn, *kn, *abase, *fbase; };
    QMat pack(const std::string& name, int col = 0, int cols = 0);
    const float* vec(const std::string& name);
    void conv(const float* x, const float* dyn, const float* base, int side, int n, float* y) const;
    void rope(int64_t pos, float* cs, float* sn) const;

    Model& m_;
    std::unique_ptr<Gguf> g_;
    std::vector<Buffer> keep_;
    std::vector<int> taps_;
    std::vector<QMat> fc_;
    std::vector<Layer> L_;
    QMat sel_hidden_;
    const float *in_norm_, *out_norm_;
    std::vector<uint8_t> prev_, next_;  // selector tables, as stored in the file
    uint32_t prev_type_, next_type_;
    int dim_, heads_, kv_heads_, hd_, ff_, block_, window_, rank_, top_, mask_;
    float eps_; std::vector<double> freq_;
    uint64_t bytes_ = 0;
};

}  // namespace mk
