// The standard perft test positions, with the reference leaf counts this repo
// verifies against. Shared by the CTest suite (tests/perft.cpp) and the bench
// tool so "the position" means the same thing everywhere: one literal to audit,
// used by both the regression tests and the throughput benchmark.
#pragma once

#include <cstdint>

namespace chessboard::test_positions {

// The starting position. Reference leaf counts, index 0 = depth 1.
inline constexpr const char* kStartFen = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";
inline constexpr std::uint64_t kStartCounts[] = {20, 400, 8902, 197281, 4865609};

// Kiwipete, rich in pins/checks/promotions (depth 3 is already heavy).
inline constexpr const char* kKiwipeteFen =
    "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1";
inline constexpr std::uint64_t kKiwipeteCounts[] = {48, 2039, 97862};

// Position 3: en passant and pin-heavy middlegame.
inline constexpr const char* kPosition3Fen = "8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1";
inline constexpr std::uint64_t kPosition3Counts[] = {14, 191, 2812, 43238};

}  // namespace chessboard::test_positions
