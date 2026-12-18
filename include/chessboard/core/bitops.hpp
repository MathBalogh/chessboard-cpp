// Bit-manipulation primitives shared by the bitboard layer and its table
// generator: portable PDEP / PEXT with an x86-64 BMI2 fast path.
//
// Semantics match Intel's _pdep_u64 / _pext_u64 exactly:
//   Pdep(x, m): scatter the low bits of x into the set-bit positions of m.
//   Pext(x, m): gather the set-bit positions of m out of x into the low bits.
//
// On targets without BMI2 (e.g. arm64) the loop fallbacks are used; they are
// branch-light and short (at most 14 iterations for slider ray masks).
#pragma once

#include <cstdint>

// --- Fast-path selection ------------------------------------------------------
// GCC/Clang: __BMI2__ is predefined only when -mbmi2 (or -march=native on a
// BMI2 part) is actually in effect, so the intrinsics compile in exactly when
// the target guarantees them at runtime.
//
// MSVC: has no equivalent predefined macro -- this was the silent gap where
// MSVC builds fell through to the loops even on BMI2 hardware. The fast path
// is selected by a one-time CPUID probe instead: PDEP/PEXT are feature bit 8
// of leaf 7 subleaf 0. The probe runs during static initialization (before
// any Pdep/Pext call) and pre-BMI2 chips get the portable loops, which are
// slower but always correct.
#if defined(__x86_64__) && defined(__BMI2__)
#include <immintrin.h>
#define CHESSBOARD_BMI2_COMPILETIME 1
#elif defined(_M_X64)
#include <intrin.h>
namespace chessboard::bitops {
inline bool Bmi2Supported() {
    int cpu_info[4]{};
    __cpuid(cpu_info, 0);
    if (cpu_info[0] < 7) return false;  // No leaf 7: no BMI2, ever.
    __cpuidex(cpu_info, 7, 0);
    return (cpu_info[1] & (1u << 8)) != 0;
}
}  // namespace chessboard::bitops
namespace {
// Static-initialization-time probe; every Pdep/Pext call happens after it.
const bool kChessboardBmi2Runtime = chessboard::bitops::Bmi2Supported();
}  // namespace
#define CHESSBOARD_BMI2_RUNTIME_PROBE 1
#endif

namespace chessboard::bitops {

namespace detail {

// Parameter name differs from PortablePext's on purpose: both take
// (value, mask), but PDEP scatters `value` into `mask` while PEXT gathers it
// out -- distinct names keep the two call shapes unconfusable at a glance.
[[nodiscard]] inline std::uint64_t PortablePdep(std::uint64_t value, std::uint64_t scatter_mask) {
    std::uint64_t result = 0;
    std::uint64_t mask = scatter_mask;
    while (mask != 0) {
        const std::uint64_t bit = mask & (~mask + 1);
        mask ^= bit;
        result |= (value & 1ULL) ? bit : 0ULL;
        value >>= 1ULL;
    }
    return result;
}

[[nodiscard]] inline std::uint64_t PortablePext(std::uint64_t value, std::uint64_t gather_mask) {
    std::uint64_t result = 0;
    unsigned shift = 0;
    std::uint64_t mask = gather_mask;
    while (mask != 0) {
        const std::uint64_t bit = mask & (~mask + 1);
#if defined(_MSC_VER)
        unsigned index = 0;
        _BitScanForward64(&index, bit);
#else
        unsigned index = static_cast<unsigned>(__builtin_ctzll(bit));
#endif
        result |= ((value >> index) & 1ULL) << shift;
        ++shift;
        mask ^= bit;
    }
    return result;
}

}  // namespace detail

#if defined(CHESSBOARD_BMI2_COMPILETIME) || defined(CHESSBOARD_BMI2_RUNTIME_PROBE)

[[nodiscard]] inline std::uint64_t Pdep(std::uint64_t x, std::uint64_t mask) {
#if defined(CHESSBOARD_BMI2_COMPILETIME)
    return _pdep_u64(x, mask);
#else
    if (!kChessboardBmi2Runtime) return detail::PortablePdep(x, mask);
    return _pdep_u64(x, mask);
#endif
}

[[nodiscard]] inline std::uint64_t Pext(std::uint64_t x, std::uint64_t mask) {
#if defined(CHESSBOARD_BMI2_COMPILETIME)
    return _pext_u64(x, mask);
#else
    if (!kChessboardBmi2Runtime) return detail::PortablePext(x, mask);
    return _pext_u64(x, mask);
#endif
}

#endif

#if !defined(CHESSBOARD_BMI2_COMPILETIME) && !defined(CHESSBOARD_BMI2_RUNTIME_PROBE)

// No BMI2 at all: the portable versions are the implementation.
[[nodiscard]] inline std::uint64_t Pdep(std::uint64_t x, std::uint64_t mask) {
    return detail::PortablePdep(x, mask);
}

[[nodiscard]] inline std::uint64_t Pext(std::uint64_t x, std::uint64_t mask) {
    return detail::PortablePext(x, mask);
}

#endif

}  // namespace chessboard::bitops
