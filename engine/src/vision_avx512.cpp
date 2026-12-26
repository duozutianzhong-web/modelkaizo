#define MK_NS vision_avx512
#define MK_AVX512 1
#include "vision_math.inl"
namespace mk { extern const VisionMath kVisionAvx512; const VisionMath kVisionAvx512 = MK_VISION_MATH("avx512"); }
