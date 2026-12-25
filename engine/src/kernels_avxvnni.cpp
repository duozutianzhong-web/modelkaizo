#define MK_NS avxvnni
#define MK_VNNI 1
#include "kernels_avx2.inl"
namespace mk { extern const Kernels kAvxVnni; const Kernels kAvxVnni = {"avxvnni", false, avxvnni::quantize, avxvnni::matmul, MK_FLOAT_KERNELS, avxvnni::index_scan, avxvnni::filter, avxvnni::expand}; }
