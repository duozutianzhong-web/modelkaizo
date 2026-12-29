// Floating point of the guest (F and D), exact to the bit with its flags. The host computes what IEEE 754 fixes; what RISC-V has of its own
// (one NaN, saturating conversions, minimum and maximum, the rounding of ties away from zero in conversions) is done here with integers.
// The flags of the host's own operations gather in its control register, from where take_flags() fetches them.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#if defined(__x86_64__) || defined(_M_X64)
#include <immintrin.h>
#else
#include <cfenv>
#endif
#ifdef _MSC_VER
#include <intrin.h>
#endif

namespace mk::vm {

enum Flag : uint32_t { NX = 1, UF = 2, OF = 4, DZ = 8, NV = 16 };
enum Rounding { RNE, RTZ, RDN, RUP, RMM };

#if defined(__x86_64__) || defined(_M_X64)
inline void host_floats() { _mm_setcsr(0x1f80); }  // to the nearest, nothing traps, no flag, small numbers kept
inline uint32_t take_flags() { const uint32_t c = _mm_getcsr(); _mm_setcsr(c & ~0x3fu); return (c >> 5 & 1) * NX | (c >> 4 & 1) * UF | (c >> 3 & 1) * OF | (c >> 2 & 1) * DZ | (c & 1) * NV; }
inline void host_rounding(int r) { static const uint32_t k[5] = {0, 3, 1, 2, 0}; _mm_setcsr((_mm_getcsr() & ~0x6000u) | k[r] << 13); }
#else
inline void host_floats() { std::fesetenv(FE_DFL_ENV); }
inline uint32_t take_flags() { const int c = std::fetestexcept(FE_ALL_EXCEPT); std::feclearexcept(FE_ALL_EXCEPT); return (c & FE_INEXACT ? NX : 0) | (c & FE_UNDERFLOW ? UF : 0) | (c & FE_OVERFLOW ? OF : 0) | (c & FE_DIVBYZERO ? DZ : 0) | (c & FE_INVALID ? NV : 0); }
inline void host_rounding(int r) { static const int k[5] = {FE_TONEAREST, FE_TOWARDZERO, FE_DOWNWARD, FE_UPWARD, FE_TONEAREST}; std::fesetround(k[r]); }
#endif
// Keeps the compiler from moving an operation over a change of the control register, or from computing it itself.
#if defined(__GNUC__) || defined(__clang__)
#if defined(__x86_64__) || defined(_M_X64)
template <class T> inline void pin(T& v) { __asm__ volatile("" : "+x"(v)); }
#else
template <class T> inline void pin(T& v) { __asm__ volatile("" : "+m"(v)); }
#endif
#define MK_FMA __attribute__((target("fma")))
#else
template <class T> inline void pin(T& v) { volatile T w = v; v = w; }
inline void pin(__m128& v) { volatile float w = _mm_cvtss_f32(v); v = _mm_set_ss(w); }  // here only the lowest number counts
inline void pin(__m128d& v) { volatile double w = _mm_cvtsd_f64(v); v = _mm_set_sd(w); }
#define MK_FMA
#endif

template <class T> struct Shape;
template <> struct Shape<float> { using U = uint32_t; static constexpr int frac = 23, bias = 127, top = 255; static constexpr U sign = 0x80000000u, nan = 0x7fc00000u, quiet = 0x00400000u, inf = 0x7f800000u; };
template <> struct Shape<double> { using U = uint64_t; static constexpr int frac = 52, bias = 1023, top = 2047; static constexpr U sign = 1ull << 63, nan = 0x7ffull << 52 | 1ull << 51, quiet = 1ull << 51, inf = 0x7ffull << 52; };

template <class T> struct Real {  // the operations on the bits of one format
    using S = Shape<T>; using U = typename S::U;
    static T of(U u) { T t; std::memcpy(&t, &u, sizeof t); return t; }
    static U bits(T t) { U u; std::memcpy(&u, &t, sizeof u); return u; }
    static bool nan(U u) { return (u & ~S::sign) > S::inf; }
    static bool signals(U u) { return nan(u) && !(u & S::quiet); }
    static U clean(T r) { pin(r); const U u = bits(r); return nan(u) ? S::nan : u; }

    static U add(U a, U b) { T x = of(a), y = of(b); pin(x); pin(y); return clean(x + y); }
    static U sub(U a, U b) { T x = of(a), y = of(b); pin(x); pin(y); return clean(x - y); }
    static U mul(U a, U b) { T x = of(a), y = of(b); pin(x); pin(y); return clean(x * y); }
    static U div(U a, U b) { T x = of(a), y = of(b); pin(x); pin(y); return clean(x / y); }
    static U root(U a) {
#if defined(__x86_64__) || defined(_M_X64)
        if constexpr (sizeof(T) == 4) { __m128 x = _mm_set_ss(of(a)); pin(x); return clean(_mm_cvtss_f32(_mm_sqrt_ss(x))); } else { __m128d x = _mm_set_sd(of(a)); pin(x); return clean(_mm_cvtsd_f64(_mm_sqrt_sd(x, x))); }
#else
        T x = of(a); pin(x); return clean(std::sqrt(x));
#endif
    }
    MK_FMA static U fused(U a, U b, U c, uint32_t& flags) {  // a * b + c
        const U m = ~S::sign; if (((a & m) == S::inf && !(b & m)) || ((b & m) == S::inf && !(a & m))) { flags |= NV; return S::nan; }  // whatever c is
#if defined(__x86_64__) || defined(_M_X64)
        if constexpr (sizeof(T) == 4) { __m128 x = _mm_set_ss(of(a)), y = _mm_set_ss(of(b)), z = _mm_set_ss(of(c)); pin(x); x = _mm_fmadd_ss(x, y, z); return clean(_mm_cvtss_f32(x)); }
        else { __m128d x = _mm_set_sd(of(a)), y = _mm_set_sd(of(b)), z = _mm_set_sd(of(c)); pin(x); x = _mm_fmadd_sd(x, y, z); return clean(_mm_cvtsd_f64(x)); }
#else
        T x = of(a); pin(x); return clean(std::fma(x, of(b), of(c)));
#endif
    }
    // The host rounds ties to the even neighbour. r is the result of a * b + c (or a / b) rounded so: if that lies exactly between r and the next
    // number away from zero, RMM takes the latter. Numbers are compared as an odd integer and a power of two.
    struct Odd { bool neg; uint64_t m; int e; };
    static Odd odd(bool neg, uint64_t m, int e) { while (m && !(m & 1)) m >>= 1, e++; return {neg, m, e}; }
    static Odd parts(U u) { const int e = int((u & ~S::sign) >> S::frac); const uint64_t f = u & ((U(1) << S::frac) - 1); return odd(u & S::sign, e ? f | uint64_t(1) << S::frac : f, (e ? e : 1) - S::bias - S::frac); }
    static bool finite(U u) { return (u & ~S::sign) < S::inf; }
    static Odd halfway(U r) { const int e = int((r & ~S::sign) >> S::frac); const uint64_t f = r & ((U(1) << S::frac) - 1); return {bool(r & S::sign), (e ? f | uint64_t(1) << S::frac : f) * 2 + 1, (e ? e : 1) - S::bias - S::frac - 1}; }
    static U away(U r, U a, U b, U c) {
        if (!finite(r) || !finite(a) || !finite(b) || !finite(c)) return r;
        const Odd t = halfway(r), x = parts(a), y = parts(b), z = parts(c); const uint64_t lo = x.m * y.m, hi = upper(x.m, y.m); const int e = x.e + y.e; const bool neg = x.neg != y.neg;  // the product is odd, too
        if (!z.m) return !hi && lo == t.m && e == t.e && neg == t.neg ? r + 1 : r;
        if (!lo && !hi) return z.m == t.m && z.e == t.e && z.neg == t.neg ? r + 1 : r;
        // Is t - c the product? Further apart than 64 places the difference would have more digits than any product.
        const int least = t.e < z.e ? t.e : z.e, st = t.e - least, sz = z.e - least; if (st > 64 || sz > 64) return r;
        uint64_t th = up_by(t.m, st), tl = st > 63 ? 0 : t.m << st, zh = up_by(z.m, sz), zl = sz > 63 ? 0 : z.m << sz; bool minus = t.neg;
        if (t.neg != z.neg) { const uint64_t l = tl + zl; th += zh + (l < tl); tl = l; }
        else { if (th < zh || (th == zh && tl < zl)) { minus = !minus; uint64_t w = th; th = zh; zh = w; w = tl; tl = zl; zl = w; } th -= zh + (tl < zl); tl -= zl; }
        if (!(th | tl)) return r;
        int at = least; while (!(tl & 1)) { tl = tl >> 1 | th << 63; th >>= 1; at++; }
        return th == hi && tl == lo && at == e && minus == neg ? r + 1 : r;
    }
    static U away_quotient(U r, U a, U b) {
        if (!finite(r) || !finite(a) || !finite(b)) return r;
        const Odd t = halfway(r), x = parts(a), y = parts(b); return x.m && y.m && !upper(t.m, y.m) && t.m * y.m == x.m && t.e + y.e == x.e ? r + 1 : r;
    }
    static uint64_t upper(uint64_t a, uint64_t b) {
#ifdef _MSC_VER
        return __umulh(a, b);
#else
        return uint64_t((unsigned __int128)a * b >> 64);
#endif
    }
    static uint64_t up_by(uint64_t m, int s) { return !s ? 0 : s > 63 ? m : m >> (64 - s); }
    static bool below(U a, U b) { const bool na = a & S::sign, nb = b & S::sign; if (na != nb) return na && ((a | b) & ~S::sign); return a != b && (na ? a > b : a < b); }  // neither is a NaN; -0 is not below +0
    static U least(U a, U b, bool most, uint32_t& flags) {
        if (signals(a) || signals(b)) flags |= NV;
        if (nan(a)) return nan(b) ? S::nan : b;
        if (nan(b)) return a;
        const bool lower = below(a, b) || (!((a | b) & ~S::sign) && (a & S::sign)); return lower != most ? a : b;
    }
    static uint64_t equal(U a, U b, uint32_t& flags) { if (nan(a) || nan(b)) { if (signals(a) || signals(b)) flags |= NV; return 0; } return a == b || !((a | b) & ~S::sign); }
    static uint64_t less(U a, U b, bool or_equal, uint32_t& flags) { if (nan(a) || nan(b)) { flags |= NV; return 0; } return below(a, b) || (or_equal && (a == b || !((a | b) & ~S::sign))); }
    static uint64_t kind(U a) {
        const bool neg = a & S::sign; const U m = a & ~S::sign; if (nan(a)) return signals(a) ? 1 << 8 : 1 << 9;
        const int k = m == S::inf ? 0 : m >= (U(1) << S::frac) ? 1 : m ? 2 : 3; return uint64_t(1) << (neg ? k : 7 - k);
    }
    // One more in the last place?
    static bool up(int r, bool neg, bool odd, uint64_t rest, uint64_t half) { switch (r) { case RNE: return rest > half || (rest == half && odd); case RDN: return neg && rest; case RUP: return !neg && rest; case RMM: return rest >= half && rest; default: return false; } }
    // To an integer of `width` bits; outside of its range the nearest one of it.
    static uint64_t integer(U a, int r, int width, bool with_sign, uint32_t& flags) {
        const bool neg = (a & S::sign) && !nan(a); const uint64_t least = with_sign ? uint64_t(-1) << (width - 1) : 0, most = with_sign ? ~least : width == 64 ? ~0ull : (1ull << width) - 1;
        const auto fit = [&](uint64_t v) { return width == 32 ? uint64_t(int64_t(int32_t(v))) : v; };
        const int e = int((a & ~S::sign) >> S::frac); const uint64_t f = a & ((U(1) << S::frac) - 1); if (e == S::top) { flags |= NV; return fit(neg ? least : most); }
        const uint64_t m = e ? f | uint64_t(1) << S::frac : f; const int shift = (e ? e : 1) - S::bias - S::frac; uint64_t v; bool inexact = false;
        if (shift >= 0) { if (shift > 63 - S::frac) { flags |= NV; return fit(neg ? least : most); } v = m << shift; }
        else {
            const int s = -shift; const uint64_t rest = s > 63 ? (m ? 1 : 0) : m & ((1ull << s) - 1), half = s > 63 ? 2 : 1ull << (s - 1); v = s > 63 ? 0 : m >> s;
            inexact = rest; v += up(r, neg, v & 1, rest, half);
        }
        if (neg ? (with_sign ? v > uint64_t(1) << (width - 1) : v != 0) : v > most) { flags |= NV; return fit(neg ? least : most); }
        if (inexact) flags |= NX;
        return fit(neg ? 0 - v : v);
    }
    static U from(uint64_t v, bool with_sign, int r, uint32_t& flags) {
        const bool neg = with_sign && int64_t(v) < 0; if (neg) v = 0 - v;
        if (!v) return 0;
        int e = 63; while (!(v >> 63)) v <<= 1, e--;
        const int s = 63 - S::frac; const uint64_t rest = v & ((1ull << s) - 1); uint64_t m = v >> s; if (rest) flags |= NX;
        m += up(r, neg, m & 1, rest, 1ull << (s - 1)); return U(neg ? S::sign : 0) | U(U(uint64_t(e + S::bias - 1) << S::frac) + U(m));  // a carry goes into the exponent
    }
};
inline uint64_t widened(uint32_t a, uint32_t& flags) { using F = Real<float>; if (F::nan(a)) { if (F::signals(a)) flags |= NV; return Shape<double>::nan; } float x = F::of(a); pin(x); return Real<double>::bits(double(x)); }
inline uint32_t narrowed(uint64_t a, bool ties_away, uint32_t& flags) {
    using D = Real<double>; if (D::nan(a)) { if (D::signals(a)) flags |= NV; return Shape<float>::nan; } double x = D::of(a); pin(x); float y = float(x); pin(y); const uint32_t r = Real<float>::bits(y); if (!ties_away || !D::finite(a) || !Real<float>::finite(r)) return r;
    const auto t = Real<float>::halfway(r); const auto z = D::parts(a); return t.m == z.m && t.e == z.e ? r + 1 : r;
}

}  // namespace mk::vm
