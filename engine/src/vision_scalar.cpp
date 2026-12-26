#define MK_NS vision_scalar
#include "vision_math.inl"
#include "kernels.h"
namespace mk {
#if defined(__x86_64__) || defined(_M_X64)
extern const VisionMath kVisionAvx2, kVisionAvx512;
#endif
const VisionMath& vision_math() {
    static const VisionMath plain = MK_VISION_MATH("scalar");
#if defined(__x86_64__) || defined(_M_X64)
    const std::string isa = kernels().name; if (isa == "avx512") return kVisionAvx512; if (isa != "scalar") return kVisionAvx2;
#endif
    return plain;
}
}  // namespace mk
