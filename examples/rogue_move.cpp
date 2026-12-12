// rogue_move: plays random *legal* moves from a FEN (or the start position)
// and prints each move in SAN. A two-minute integration smoke test you can
// run by hand -- if the library's generator, legality filter and SAN writer
// agree, this program never aborts and always ends in a real game state.
//
// Usage:
//   rogue_move [FEN] [--seed N]
//
// Build with the rest of the tools:  cmake -B build -DCHESSBOARD_BUILD_TOOLS=ON
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <string>

#include "chessboard/core/board.hpp"
#include "chessboard/core/move.hpp"

namespace cb = chessboard;

int main(int argc, char** argv) {
    std::string fen = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";
    unsigned seed =
        static_cast<unsigned>(std::chrono::steady_clock::now().time_since_epoch().count());
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--seed" && i + 1 < argc) {
            seed = static_cast<unsigned>(std::strtoul(argv[++i], nullptr, 10));
        } else {
            fen = arg;
        }
    }

    cb::Position pos;
    if (!cb::Position::FromFen(fen, pos)) {
        std::fprintf(stderr, "rogue_move: bad FEN: %s\n", fen.c_str());
        return 1;
    }
    std::mt19937 rng(seed);

    int ply = 0;
    while (ply < 200) {
        cb::Move moves[256];
        const int n = pos.GenerateLegalMoves(std::span{moves});
        if (n == 0) {
            std::printf("game over after %d plies: %s\n", ply,
                        pos.IsInCheck() ? "checkmate" : "stalemate");
            return 0;
        }
        const cb::Move m = moves[rng() % static_cast<unsigned>(n)];
        std::printf("%d. %s\n", pos.FullmoveNumber(), pos.ToSan(m).c_str());
        cb::Position::Frame frame;
        if (!pos.MakeMove(m, frame, true)) {
            std::fprintf(stderr, "rogue_move: internal disagreement on move %u\n",
                         static_cast<unsigned>(m));
            return 1;
        }
        ++ply;
    }
    std::printf("stopped at ply limit\n");
    return 0;
}
