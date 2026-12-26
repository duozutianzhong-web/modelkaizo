// The search for the bits of R2, R3 and R4 (see qmat.h) that keep a matrix's OUTPUT nearest to the original's.
#pragma once
#include <vector>

#include "qmat.h"
#include "threadpool.h"

namespace mk {

// The second moments H of the inputs, H = M D M^T with M upper triangular and ones on its diagonal, in the order of the places: rings one
// after the other, inside a ring by ring_place(). An error e of a row then costs the sum over the places j of
// D[j] * (e[j] + sum over i < j of e[i] M[i][j])^2: what earlier places have done wrong is part of what a later one aims at.
struct Moments { int n = 0; std::vector<float> M, D; };  // M empty: the inputs are taken as independent
void add_moments(const float* x, size_t tokens, int n, float weight, std::vector<float>& H, ThreadPool& pool);  // the lower half, by inputs
Moments factor(const std::vector<float>& H, int n, float damp, bool feedback, ThreadPool& pool);  // damp: added to every number of the diagonal, as a share of it: so much less the inputs are trusted to go together as they did in the words seen

RingTable train_table(Fmt f, int tries, ThreadPool& pool);  // on normally distributed numbers, for rows of size 1
// The groups of a matrix, as in a model file. cost: of each row, by the moments.
std::vector<uint8_t> search(Fmt f, const RingTable& t, const float* w, int rows, int nc, const Moments& m, ThreadPool& pool, std::vector<double>* cost = nullptr);
void products(const float* w, int rows, int nc, const float* x, size_t tokens, float* out, ThreadPool& pool);  // out: [token][row]
double output_size(const float* w, int rows, int nc, const std::vector<float>& H, ThreadPool& pool);  // the sum of the squares of w * x over the inputs that H is made from
std::vector<float> decode(Fmt f, const RingTable& t, const std::vector<uint8_t>& g, int rows, int nc);

}  // namespace mk
