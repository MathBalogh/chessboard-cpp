// Perft: the classic move-generation correctness suite. Leaf counts are the
// published reference values; a mismatch means the generator disagrees with
// every other engine on earth, which is the point of the test.
#include <cstdint>
#include <string>

#include "chessboard/core/board.hpp"
#include "chessboard/core/move.hpp"
#include "harness.h"

namespace {

using chessboard::Position;
using chessboard::Move;

std::uint64_t RunPerft(const Position& pos, int depth) {
    if (depth == 0) return 1;
    Move moves[256];
    const int count = pos.GenerateLegalMoves(std::span{moves});
    if (depth == 1) return static_cast<std::uint64_t>(count);
    std::uint64_t nodes = 0;
    for (int i = 0; i < count; ++i) {
        Position scratch = pos;
        Position::Frame frame;
        if (!scratch.MakeMove(moves[i], frame, true)) continue;
        nodes += RunPerft(scratch, depth - 1);
    }
    return nodes;
}

// Runs every depth against the reference table and throws one descriptive
// TestFailure on the first disagreement.
void ExpectPerft(const char* name, const char* fen, const std::uint64_t* counts, int depths) {
    Position pos;
    if (!Position::FromFen(fen, pos)) {
        throw tests::TestFailure(std::string(name) + ": FEN rejected: " + fen);
    }
    for (int d = 1; d <= depths; ++d) {
        const std::uint64_t actual = RunPerft(pos, d);
        if (actual != counts[d - 1]) {
            throw tests::TestFailure(std::string(name) + " depth " + std::to_string(d) +
                                     ": got " + std::to_string(actual) + ", want " +
                                     std::to_string(counts[d - 1]));
        }
    }
}

// Reference counts, index 0 = depth 1.
constexpr std::uint64_t kStartCounts[] = {20, 400, 8902, 197281, 4865609};
constexpr std::uint64_t kKiwipeteCounts[] = {48, 2039, 97862};
constexpr std::uint64_t kPos3Counts[] = {14, 191, 2812, 43238};

CHESSBOARD_TEST(perft_startpos) {
    ExpectPerft("startpos",
                "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1", kStartCounts, 4);
}

CHESSBOARD_TEST(perft_kiwipete) {
    ExpectPerft("kiwipete",
                "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1",
                kKiwipeteCounts, 3);
}

CHESSBOARD_TEST(perft_position3) {
    ExpectPerft("position3", "8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1", kPos3Counts, 4);
}

}  // namespace
