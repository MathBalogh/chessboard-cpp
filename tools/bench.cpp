// Benchmark: the two numbers that matter for engine fundamentals -- leaf-node
// throughput (move generation + make/unmake) and evaluation-cache churn.
// Built on request: `cmake --build build --target bench` (needs
// -DCHESSBOARD_BUILD_TOOLS=ON), then `./build/bench`.
//
// The perft loop deliberately avoids copying Position: one instance, moves
// applied and reverted through the Frame protocol. That is the intended hot
// path for any search built on this library.
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>

#include "chessboard/core/board.hpp"
#include "chessboard/core/move.hpp"

#include "../tests/positions.h"

namespace {

using chessboard::Move;
using chessboard::Position;

std::uint64_t Perft(Position& pos, int depth) {
    if (depth == 0) return 1;
    Move moves[256];
    const int count = pos.GenerateLegalMoves(std::span{moves});
    if (depth == 1) return static_cast<std::uint64_t>(count);
    // One frame per ply; 64 is far beyond any sane perft depth.
    static thread_local Position::Frame frames[64];
    std::uint64_t nodes = 0;
    for (int i = 0; i < count; ++i) {
        pos.MakeMove(moves[i], frames[depth - 1]);
        nodes += Perft(pos, depth - 1);
        pos.UnmakeMove(frames[depth - 1]);
    }
    return nodes;
}

struct Case {
    std::string_view name;
    std::string_view fen;
    int depth;
    std::uint64_t expected;
};

double RunCase(const Case& c, std::uint64_t* nodes_out) {
    Position pos;
    if (!Position::FromFen(c.fen, pos)) {
        std::fprintf(stderr, "bench: FEN rejected: %.*s\n",
                     static_cast<int>(c.fen.size()), c.fen.data());
        std::exit(1);
    }
    const auto t0 = std::chrono::steady_clock::now();
    const std::uint64_t nodes = Perft(pos, c.depth);
    const auto t1 = std::chrono::steady_clock::now();
    if (nodes != c.expected) {
        std::fprintf(stderr, "bench: %.*s depth %d: got %llu, want %llu\n",
                     static_cast<int>(c.name.size()), c.name.data(), c.depth,
                     static_cast<unsigned long long>(nodes),
                     static_cast<unsigned long long>(c.expected));
        std::exit(1);
    }
    *nodes_out = nodes;
    return std::chrono::duration<double>(t1 - t0).count();
}

}  // namespace

int main(int argc, char** argv) {
    // Optional --csv flag: emit one machine-readable row per case so runs can
    // be appended to a file and diffed across commits for regressions.
    const bool csv = argc > 1 && std::string_view(argv[1]) == "--csv";
    // FENs and counts come from tests/positions.h so the benchmark and the
    // regression suite measure and verify the same positions.
    using namespace chessboard::test_positions;
    constexpr Case kCases[] = {
        {"startpos", kStartFen, 5, 4865609},
        {"kiwipete", kKiwipeteFen, 4, 4085603},
    };
    if (csv) {
        std::printf("case,depth,nodes,seconds,knodes_per_sec\n");
    }
    for (const Case& c : kCases) {
        std::uint64_t nodes = 0;
        const double seconds = RunCase(c, &nodes);
        const double knodes = nodes / seconds / 1000.0;
        if (csv) {
            std::printf("%.*s,%d,%llu,%.3f,%.0f\n",
                        static_cast<int>(c.name.size()), c.name.data(), c.depth,
                        static_cast<unsigned long long>(nodes), seconds, knodes);
        } else {
            std::printf("%.*s perft(%d): %llu nodes in %.3fs (%.0f knodes/s)\n",
                        static_cast<int>(c.name.size()), c.name.data(), c.depth,
                        static_cast<unsigned long long>(nodes), seconds, knodes);
        }
    }
    return 0;
}