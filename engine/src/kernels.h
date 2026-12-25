// CPU kernels, selected once at start-up for the running processor.
#pragma once
#include "qmat.h"

namespace mk {

// One head of the gated delta rule over n new tokens. The state update of earlier tokens is kept as a low-rank
// correction (`pend_*`) and folded into S during the next read, so S is walked once per call and undoing rejected
// draft tokens costs nothing.
struct GdnHead {
    float* S;              // [dk][dv]
    int dk, dv;
    int pend = 0;          // corrections to fold in: S = pend_decay * S + sum_p pend_coef[p] * pend_k[p] (outer) pend_d[p]
    float pend_decay = 1;
    const float* pend_coef = nullptr;
    const float* pend_k = nullptr;  // [pend][dk]
    const float* pend_d = nullptr;  // [pend][dv]
    int n = 0;
    const float* k = nullptr;  // [n][dk], normalised
    const float* q = nullptr;  // [n][dk], normalised and scaled
    const float* v = nullptr;  // [n][dv]
    const float* beta = nullptr;
    const float* decay = nullptr;
    float* delta = nullptr;  // [n][dv] out: the value correction each token writes
    float* out = nullptr;    // [n][dv]
    float* tmp = nullptr;    // [2n][dv] scratch
};

struct Kernels {
    const char* name;
    bool native_x3;  // reads X3 directly; otherwise experts are expanded to N4 when loaded
    void (*quantize)(const float* x, int nc, int8_t* q, int8_t* qp, float* scale, int32_t* sum16);
    // out[i][r - g0*16] = row r of m times input i, for the rows of groups [g0, g1).
    void (*matmul)(const QMat& m, const QInput* in, int n, float* out, size_t stride, int g0, int g1);
    void (*rms_norm)(const float* x, const float* w, int n, float eps, float* out);
    void (*l2_norm)(const float* x, int n, float eps, float scale, float* out);
    void (*silu)(float* x, int n);
    void (*silu_mul)(float* g, const float* u, int n);           // g = silu(g) * u
    void (*sigmoid_mul)(float* x, const float* g, int n);        // x *= sigmoid(g)
    void (*softmax)(float* x, int n);
    void (*add_scaled)(float* y, const float* x, float a, int n);  // y += a * x
    void (*gate_mean)(const float* xn, const float* g, int streams, int n, float* out);  // mean over streams of xn * sigmoid(g)
    void (*conv4_silu)(const float* const h[4], const float* const w[4], int n, float* out);
    void (*gdn)(const GdnHead& a);
    void (*rope_angles)(const float* ac, const float* as, const float* bc, const float* bs, int n, float* oc, float* os);  // angle addition
    // Dot products of nq queries with one stored key whose first 2*rot dimensions still need rotating.
    void (*kv_scores)(const float* q, int nq, int dim, const int8_t* k, float ks, const float* cos, const float* sin, int rot, float* out);
    // out[h] += sum_t p[h*ldp + t] * vs[t] * v[t]
    void (*kv_accum)(const int8_t* const* v, const float* vs, int nt, const float* p, size_t ldp, int nq, int dim, float* out);
    // keys: groups of 16 interleaved 128-dim keys stored with an offset of 128. score = ks * sum_h max(0, q_h . k) * qs_h
    void (*index_scan)(const int8_t* q, const float* qs, int nq, int dim, const uint8_t* keys, const float* ks, int groups, float* out);
};

const Kernels& kernels();                     // best for this CPU, or the one named by MK_ISA
const Kernels* kernels_by_name(const char* name);  // nullptr if unknown or unsupported here
std::vector<const Kernels*> supported_kernels();

}  // namespace mk
