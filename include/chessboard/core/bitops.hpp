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

#if defined(__x86_64__) && defined(__BMI2__)
#include <immintrin.h>
#define CHESSBOARD_HAVE_BMI2 1
#endif

namespace chessboard::bitops {

#ifdef CHESSBOARD_HAVE_BMI2

[[nodiscard]] inline std::uint64_t Pdep(std::uint64_t x, std::uint64_t mask) {
    return _pdep_u64(x, mask);
}

[[nodiscard]] inline std::uint64_t Pext(std::uint64_t x, std::uint64_t mask) {
    return _pext_u64(x, mask);
}

#else

// Scatter/gather one set bit of `mask` at a time. `bit = mask & -mask` yields
// the lowest set bit; clearing it and testing x's LSB consumes one x bit per
// mask bit, which is exactly PDEP/PEXT order.
[[nodiscard]] inline std::uint64_t Pdep(std::uint64_t x, std::uint64_t mask) {
    std::uint64_t result = 0;
    while (mask != 0) {
        const std::uint64_t bit = mask & (~mask + 1);
        mask ^= bit;
        result |= (x & 1) ? bit : 0;
        x >>= 1;
    }
    return result;
}

[[nodiscard]] inline std::uint64_t Pext(std::uint64_t x, std::uint64_t mask) {
    std::uint64_t result = 0;
    unsigned shift = 0;
    while (mask != 0) {
        const std::uint64_t bit = mask & (~mask + 1);
        result |= ((x >> __builtin_ctzll(bit)) & 1) << shift;
        ++shift;
        mask ^= bit;
    }
    return result;
}

#endif

}  // namespace chessboard::bitops
