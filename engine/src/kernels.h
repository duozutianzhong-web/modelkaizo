// CPU kernels, selected once at start-up for the running processor.
#pragma once
#include "card_math.h"
#include "qmat.h"

#if defined(_MSC_VER) && !defined(__clang__)
#include <intrin.h>
#define MK_PREFETCH(p) _mm_prefetch(reinterpret_cast<const char*>(p), _MM_HINT_T0)
#define MK_PREFETCH_FAR(p) _mm_prefetch(reinterpret_cast<const char*>(p), _MM_HINT_T1)  // not into the nearest cache
#else
#define MK_PREFETCH(p) __builtin_prefetch(p)
#define MK_PREFETCH_FAR(p) __builtin_prefetch(p, 0, 2)  // not into the nearest cache
#endif

namespace mk {

// One head of the gated delta rule over n new tokens. The state update of earlier tokens is kept as a low-rank
// correction (`pend_*`) and folded into S during the next read, so S is walked once per call and undoing rejected
// draft tokens costs nothing.
// One head of the gated delta rule. The state matrix changes only every kGroup tokens (gdn_fold); in between, each token
// is computed from it plus the updates of the group's earlier tokens. Results therefore do not depend on batching.
constexpr int kGroup = 16;
struct GdnHead {
    const float* S;           // [dk][dv] before the group's first token
    int dk, dv, done, n;      // tokens of the group already processed, and new ones
    const float* k;           // [done + n][dk], normalised
    const float* decay;       // [done + n]
    float* delta;             // [done + n][dv]; the new rows are written
    const float *q, *v, *beta;  // [n][dk] normalised and scaled, [n][dv], [n]
    float* out;               // [n][dv]
    float* tmp;               // [2n][dv]
};

// The same with a decay per key channel instead of one per head, for one square head of size d.
struct KdaHead {
    const float* S;                // [d][d] before the group's first token
    int d, done, n;
    const float *k, *decay;        // [done + n][d]
    float* delta;                  // [done + n][d]; the new rows are written
    const float *q, *v, *beta;     // [n][d] normalised and scaled, [n][d], [n]
    float* out;                    // [n][d]
    float* tmp;                    // [4n + kGroup][d]
};

constexpr int kMost = 60;  // inputs a matrix product takes on at a time: the weights are unpacked once for all of them
constexpr int kIndexHeads = 32;  // most query heads index_scan takes

struct Kernels {
    const char* name;
    // When the experts in codebook layouts stay compact in RAM instead of being expanded when loaded: if the cache could hold less than
    // this share of them expanded. 0: never, 1: always.
    float compact_below;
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
    void (*gdn_fold)(const float* S, float* to, int dk, int dv, const float* k, const float* delta, const float* decay);  // a complete group
    void (*kda)(const KdaHead& a);
    void (*kda_fold)(const float* S, float* to, int d, const float* k, const float* delta, const float* decay);
    void (*kda_decay)(float* x, const float* bias, float a, float low, int n);   // x = exp(low * sigmoid(-(x + bias) * a)); low = 0: exp(softplus(x + bias) * a)
    void (*silu_mul_clamped)(float* g, const float* u, float limit, int n);      // both are limited first: g from above, u on both sides
    void (*rope_angles)(const float* ac, const float* as, const float* bc, const float* bs, int n, float* oc, float* os);  // angle addition
    // Attention over keys and values stored in 8 bits, one row of `dim` (a multiple of 128) per token, as floats: out = a * scale,
    // and the first 2*rot dimensions rotated.
    void (*kv_floats)(const int8_t* a, float scale, const float* cos, const float* sin, int rot, int dim, float* out);
    void (*kv_scores)(const float* q, int nq, int dim, const float* const* k, int nk, float* out, size_t ldo);  // out[h][t] = q_h . k_t
    void (*kv_accum)(const float* const* v, int nv, const float* p, size_t ldp, int nq, int dim, float* out);     // out[h] += sum_t p[h][t] v[t]
    void (*gelu_mul)(float* g, const float* u, int n);  // g = gelu(g) * u
    // Attention over keys and values kept as half floats, one row of `dim` (a multiple of 16, at most 1024) per token.
    void (*to_half)(const float* x, uint16_t* h, int n);
    void (*half_scores)(const float* q, size_t ldq, int nq, int dim, const uint16_t* k, int nk, float* out, size_t ldo);  // out[h][t] = q_h . k_t
    void (*half_mix)(const float* p, size_t ldp, int nq, const uint16_t* const* v, int nv, int dim, float* out, size_t ldo);     // out[h] += sum_t p[h][t] v[t]; nv: a multiple of 8
    void (*weighted_sum)(const float* x, const float* w, int m, int n, float* out);  // out = sum_h w[h] * x[h][0..n)
    void (*join_streams)(float* x, const float* y, const float* w, const float* comb, int n);  // 4 streams: x[d] = w[d] * y + sum_s comb[4s + d] * x[s]
    // keys: groups of 16 interleaved 128-dim keys stored with an offset of 128. score = ks * sum_h max(0, q_h . k) * qs_h
    void (*index_scan)(const int8_t* q, const float* qs, int nq, int dim, const uint8_t* keys, const float* ks, int groups, float* out);
    int (*filter)(const float* x, int n, float above, int* idx);  // indices with x > above, ascending
    void (*expand)(Fmt f, const uint8_t* src, int nc, uint8_t* dst);  // expand_group, as fast as this CPU can
    bool card = false;  // what is not up to these functions is computed as by the graphics card: see card_math.h
};

inline float one_sigmoid(const Kernels& K, float x) { return K.card ? card_sigmoid(x) : 1.0f / (1.0f + std::exp(-x)); }

const Kernels& kernels();                     // best for this CPU, or the one named by MK_ISA
const Kernels* kernels_by_name(const char* name);  // nullptr if unknown or unsupported here
std::vector<const Kernels*> supported_kernels();
struct CpuCrypto { bool aes = false, vaes = false; }; CpuCrypto cpu_crypto();  // what crypt.h can use here

}  // namespace mk
