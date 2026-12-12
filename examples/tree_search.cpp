// tree_search: the smallest useful engine you can build on this library --
// a fixed-depth negamax with alpha-beta pruning, MVV-LVA move ordering and a
// caller-owned repetition ring. Nothing here is clever; the point is to show
// the intended integration shape of every contract the library documents:
//
//   * Position is a value type -- the search tree gets its own copy per node,
//     and make/unmake restores it exactly (frame stack, one per ply).
//   * Move generation fills a caller-owned span; captures come first only
//     because the order function says so.
//   * History (Zobrist keys) lives OUTSIDE Position in a RepetitionRing, so
//     copies stay cheap and the ring survives across plies by protocol:
//     push the current key before MakeMove, restore it after UnmakeMove.
//   * Evaluation is Position::TaperedScore() from the side-to-move's view.
//
// Usage:
//   tree_search [FEN] [--depth N] [--seed N]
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

namespace {

constexpr int kMaxPly = 64;      // Deeper than any sensible depth; bounds the frame stack.
constexpr int kInfinity = 30000; // Centipawn sentinel well beyond any real score.

// Negamax with alpha-beta. `ring` holds the Zobrist keys of every position on
// the current path plus the root history; a position seen before is scored as
// a draw, which both detects repetitions and prunes transposition-free trees.
int Search(const cb::Position& pos, int depth, int alpha, int beta,
           cb::Position::RepetitionRing& ring) {
    if (depth == 0) {
        return pos.Side() == cb::White ? pos.TaperedScore() : -pos.TaperedScore();
    }
    if (cb::Position::IsRepetition(pos.Key(), ring)) {
        return 0;  // Draw by repetition on the current path.
    }

    cb::Move moves[256];
    const int n = pos.GenerateLegalMoves(std::span{moves});
    if (n == 0) {
        // No moves: checkmate (bad score) or stalemate (draw).
        return pos.IsInCheck() ? -kInfinity + (kMaxPly - depth) : 0;
    }

    // MVV-LVA ordering: captures and promotions first. The order function is
    // pure -- it reads the position but never mutates it.
    int order[256];
    for (int i = 0; i < n; ++i) {
        order[i] = -cb::Position::MoveOrderScore(pos, moves[i]);
    }

    int best = -kInfinity;
    for (int i = 0; i < n; ++i) {
        // Selection sort on the fly: pull the least-scored remaining move
        // forward. O(n^2) with n <= ~218 is invisible next to the tree itself.
        int pick = i;
        for (int j = i + 1; j < n; ++j) {
            if (order[j] < order[pick]) pick = j;
        }
        if (pick != i) {
            std::swap(moves[i], moves[pick]);
            std::swap(order[i], order[pick]);
        }

        cb::Position child = pos;  // Value semantics: the whole subtree gets a copy.
        cb::Position::Frame frame;
        if (!child.MakeMove(moves[i], frame)) continue;  // Generated moves are legal.
        // Push/restore protocol: snapshot the ring window before pushing, put
        // it back afterwards. Restoring count as well as head matters -- a
        // full ring's Push evicts the oldest slot, and that eviction must be
        // undone too, not just the head pointer stepped back.
        const int saved_count = ring.count;
        const int saved_head = ring.head;
        ring.Push(child.Key());
        const int score = -Search(child, depth - 1, -beta, -alpha, ring);
        ring.count = saved_count;
        ring.head = saved_head;

        if (score > best) best = score;
        if (best > alpha) alpha = best;
        if (alpha >= beta) break;  // Fail-soft cutoff: opponent wouldn't allow this.
    }
    return best;
}

// Root driver: builds the history ring from the game so far, searches, and
// prints the chosen move in SAN with its score.
cb::Move SelectRootMove(const cb::Position& pos, int depth,
                        cb::Position::RepetitionRing& ring, int* out_score) {
    cb::Move moves[256];
    const int n = pos.GenerateLegalMoves(std::span{moves});
    int best = -kInfinity;
    cb::Move best_move = moves[0];
    for (int i = 0; i < n; ++i) {
        cb::Position child = pos;
        cb::Position::Frame frame;
        if (!child.MakeMove(moves[i], frame)) continue;
        const int saved_count = ring.count;
        const int saved_head = ring.head;
        ring.Push(child.Key());
        const int score = -Search(child, depth - 1, -kInfinity, kInfinity, ring);
        ring.count = saved_count;
        ring.head = saved_head;
        if (score > best) {
            best = score;
            best_move = moves[i];
        }
    }
    *out_score = best;
    return best_move;
}

}  // namespace

int main(int argc, char** argv) {
    std::string fen = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";
    int depth = 3;
    unsigned seed =
        static_cast<unsigned>(std::chrono::steady_clock::now().time_since_epoch().count());
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--depth" && i + 1 < argc) {
            depth = std::atoi(argv[++i]);
        } else if (arg == "--seed" && i + 1 < argc) {
            seed = static_cast<unsigned>(std::strtoul(argv[++i], nullptr, 10));
        } else {
            fen = arg;
        }
    }
    if (depth < 1 || depth > 6) {
        std::fprintf(stderr, "tree_search: depth must be 1..6 (got %d)\n", depth);
        return 1;
    }

    cb::Position pos;
    if (!cb::Position::FromFen(fen, pos)) {
        std::fprintf(stderr, "tree_search: bad FEN: %s\n", fen.c_str());
        return 1;
    }
    std::mt19937 rng(seed);

    cb::Position::RepetitionRing ring;  // Empty at the root: fresh game.
    ring.Push(pos.Key());  // Root key in the window, so a search path that
                           // returns to the root position sees the repetition.
    int score = 0;
    const cb::Move m = SelectRootMove(pos, depth, ring, &score);
    std::printf("depth %d: %s (score %+.2f)\n", depth, pos.ToSan(m).c_str(),
                score / 100.0);

    // Play the engine's move, then keep playing randomly against it until the
    // game ends, so the example also exercises make/unmake and the ring over
    // a full game rather than a single decision.
    cb::Position::Frame frame;
    std::printf("1. %s\n", pos.ToSan(m).c_str());  // SAN before the move: ToSan reads the pre-move state.
    pos.MakeMove(m, frame);

    int ply = 1;
    while (ply < 200) {
        cb::Move moves[256];
        const int n = pos.GenerateLegalMoves(std::span{moves});
        if (n == 0) {
            std::printf("game over after %d plies: %s\n", ply,
                        pos.IsInCheck() ? "checkmate" : "stalemate");
            return 0;
        }
        const cb::Move rm = moves[rng() % static_cast<unsigned>(n)];
        std::printf("%d. %s\n", pos.FullmoveNumber(), pos.ToSan(rm).c_str());
        pos.MakeMove(rm, frame);
        ++ply;
    }
    std::printf("stopped at ply limit\n");
    return 0;
}
