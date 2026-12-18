// Perft: the classic move-generation correctness suite. Leaf counts are the
// published reference values; a mismatch means the generator disagrees with
// every other engine on earth, which is the point of the test.
#include <cstdint>
#include <string>

#include "chessboard/core/board.hpp"
#include "chessboard/core/move.hpp"
#include "harness.h"
#include "positions.h"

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

using chessboard::test_positions::kStartCounts;
using chessboard::test_positions::kStartFen;
using chessboard::test_positions::kKiwipeteCounts;
using chessboard::test_positions::kKiwipeteFen;
using chessboard::test_positions::kPosition3Counts;
using chessboard::test_positions::kPosition3Fen;

CHESSBOARD_TEST(perft_startpos) {
    ExpectPerft("startpos", kStartFen, kStartCounts, 4);
}

CHESSBOARD_TEST(perft_kiwipete) {
    ExpectPerft("kiwipete", kKiwipeteFen, kKiwipeteCounts, 3);
}

CHESSBOARD_TEST(perft_position3) {
    ExpectPerft("position3", kPosition3Fen, kPosition3Counts, 4);
}

}  // namespace
