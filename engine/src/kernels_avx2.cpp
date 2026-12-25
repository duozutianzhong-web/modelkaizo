#define MK_NS avx2
#include "kernels_avx2.inl"
namespace mk { extern const Kernels kAvx2; const Kernels kAvx2 = {"avx2", false, avx2::quantize, avx2::matmul, MK_FLOAT_KERNELS, avx2::index_scan, avx2::filter, avx2::expand}; }
