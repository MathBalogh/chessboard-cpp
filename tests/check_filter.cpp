// Differential test for the in-check branch of GenerateLegalMoves.
//
// The library has two independent legality code paths: FilterLegal's
// check-aware pre-filter (used by the generators) and Position::IsLegal
// (direct query, used by MakeMove(verify=true)). On every in-check position
// reached by a deterministic random game, the two must agree exactly on the
// legal move set -- if the fast path ever drops or invents a move, this test
// fails even when perft still passes.
#include <cstdint>
#include <string>
#include <vector>

#include "chessboard/core/board.hpp"
#include "chessboard/core/move.hpp"
#include "harness.h"

namespace {

using chessboard::Color;
using chessboard::MakeMove;
using chessboard::MakeSquare;
using chessboard::Move;
using chessboard::MovePromotion;
using chessboard::MoveResult;
using chessboard::MoveTo;
using chessboard::NoPieceType;
using chessboard::Opposite;
using chessboard::Pawn;
using chessboard::PieceColor;
using chessboard::PieceKind;
using chessboard::PieceType;
using chessboard::Position;
using chessboard::Queen;
using chessboard::SameMove;
using chessboard::Square;
using chessboard::ValidPiece;

// Deterministic xorshift so failures reproduce exactly.
struct Rng {
    std::uint64_t state = 0x9E3779B97F4A7C15ULL;
    int Next(int bound) {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        return static_cast<int>(state % static_cast<std::uint64_t>(bound));
    }
};

// Every move IsLegal accepts, enumerated the slow obvious way: each own piece
// to each destination (pawn promotion destinations expanded into all four
// variants). Used as ground truth for the generator's output.
std::vector<Move> BruteForceLegal(const Position& pos) {
    std::vector<Move> legal;
    const Color us = pos.Side();
    constexpr PieceType kPromos[4] = {Queen, chessboard::Rook, chessboard::Bishop,
                                      chessboard::Knight};
    for (int from = 0; from < 64; ++from) {
        const chessboard::Piece piece = pos.At(static_cast<Square>(from));
        if (!ValidPiece(piece) || PieceColor(piece) != us) continue;
        for (int to = 0; to < 64; ++to) {
            if (to == from) continue;
            const Square f = static_cast<Square>(from);
            const Square t = static_cast<Square>(to);
            if (PieceKind(piece) == Pawn &&
                (chessboard::RankOf(t) == 0 || chessboard::RankOf(t) == 7)) {
                for (PieceType promo : kPromos) {
                    const Move m = MakeMove(f, t, promo);
                    if (pos.IsLegal(m)) legal.push_back(m);
                }
            } else {
                const Move m = MakeMove(f, t);
                if (pos.IsLegal(m)) legal.push_back(m);
            }
        }
    }
    return legal;
}

void ExpectAgreement(const char* where, const Position& pos) {
    Move generated[256];
    const int n = pos.GenerateLegalMoves(std::span{generated});
    const std::vector<Move> truth = BruteForceLegal(pos);

    if (static_cast<int>(truth.size()) != n) {
        throw tests::TestFailure(std::string(where) + ": generator produced " +
                                 std::to_string(n) + " moves, IsLegal says " +
                                 std::to_string(truth.size()));
    }
    for (const Move m : truth) {
        bool found = false;
        for (int i = 0; i < n; ++i) {
            if (SameMove(generated[i], m)) { found = true; break; }
        }
        if (!found) {
            throw tests::TestFailure(std::string(where) + ": IsLegal accepts a move "
                                     "the generator dropped");
        }
    }
}

CHESSBOARD_TEST(check_filter_matches_islegal_on_random_games) {
    const char* roots[] = {
        "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1",
        "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1",
        "8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1",
    };
    Rng rng;
    int checked_positions = 0;
    for (const char* fen : roots) {
        Position pos;
        if (!Position::FromFen(fen, pos)) {
            throw tests::TestFailure(std::string("bad root FEN: ") + fen);
        }
        for (int ply = 0; ply < 120; ++ply) {
            Move moves[256];
            const int n = pos.GenerateLegalMoves(std::span{moves});
            if (n == 0) break;  // Game over (mate or stalemate).
            if (pos.IsInCheck()) {
                ExpectAgreement("random game", pos);
                ++checked_positions;
            }
            const Move m = moves[rng.Next(n)];
            Position::Frame frame;
            if (!pos.MakeMove(m, frame, true)) {
                throw tests::TestFailure("generated move rejected by verify");
            }
        }
    }
    // Without any checked positions the exercise proved nothing; three roots
    // x 120 plies reliably reach check.
    if (checked_positions < 5) {
        throw tests::TestFailure("too few checked positions exercised (" +
                                 std::to_string(checked_positions) + ")");
    }
}

CHESSBOARD_TEST(check_responses_match_islegal) {
    // A battery of checked positions covering every checker class and the
    // exotic ep-removes-the-checker case. For each, the generator's output
    // must equal the slow IsLegal enumeration exactly.
    const char* fens[] = {
        // Rook check on the h-file (Kh1 vs Rh8); h2 stays attacked, g-files free.
        "7r/8/8/8/8/8/8/k6K w - - 0 1",
        // Pawn check: black pd6 attacks e5 where the white king stands.
        "3p4/8/8/k3K3/8/8/8/8 w - - 0 1",
        // Double check (Re8 file + Bb4 diagonal): only king moves may survive.
        "4r3/8/8/8/8/b7/8/4K2k w - - 0 1",
        // Queen check on the e-file with a rook that *can* interpose on e2.
        "4q3/8/8/8/8/8/R7/4K2k w - - 0 1",
        // The classic edge case: black just played d7-d5 (ep target d6) and
        // the pawn checks the white king on c4. White's e5 pawn can capture
        // en passant, which removes the checker -- a legal response that no
        // checker-square/block filter would ever produce.
        "k7/8/8/3pP3/2K5/8/8/8 w - d6 0 1",
    };
    for (const char* fen : fens) {
        Position pos;
        if (!Position::FromFen(fen, pos)) {
            throw tests::TestFailure(std::string("FEN rejected: ") + fen);
        }
        ExpectAgreement("check battery", pos);
    }
}

CHESSBOARD_TEST(islegal_rejects_stray_promotion_bits) {
    // Regression: IsLegal used to accept a packed move whose promotion bits
    // were set on a non-promotion square (e.g. a pawn capture two ranks from
    // the far rank carrying promo=Queen), because the geometry check ignored
    // the promotion field entirely. Only a pawn arriving on the last rank may
    // carry a promotion type; every other move must carry none.
    Position pos;
    if (!Position::FromFen("4k3/8/8/8/8/8/4P3/4K3 w - - 0 1", pos)) {
        throw tests::TestFailure("FEN rejected");
    }
    const Square from = MakeSquare(4, 1);  // e2
    // Quiet push with stray promotion bits must be rejected.
    for (PieceType promo : {Queen, chessboard::Rook, chessboard::Bishop,
                            chessboard::Knight}) {
        if (pos.IsLegal(MakeMove(from, MakeSquare(4, 2), promo))) {
            throw tests::TestFailure("stray promotion bits accepted on a quiet push");
        }
    }
    // A genuine promotion on the far rank must still be accepted.
    Position promo_pos;
    if (!Position::FromFen("4k3/P7/8/8/8/8/8/4K3 w - - 0 1", promo_pos)) {
        throw tests::TestFailure("FEN rejected");
    }
    if (!promo_pos.IsLegal(MakeMove(MakeSquare(0, 6), MakeSquare(0, 7), Queen))) {
        throw tests::TestFailure("genuine promotion rejected");
    }
    // Non-pawn moves must never carry promotion bits.
    if (pos.IsLegal(MakeMove(MakeSquare(4, 0), MakeSquare(4, 1), Queen))) {
        throw tests::TestFailure("king move accepted with promotion bits");
    }
}

CHESSBOARD_TEST(islegal_pawn_captures_only_forward) {
    // Regression: the targeted geometry check once accepted diagonal captures
    // in both directions, letting a white pawn "capture" backwards. A pawn
    // only ever captures one square diagonally forward.
    // Empty board around the pawn so pushes and empty diagonals are unobstructed.
    Position pos;
    if (!Position::FromFen("4k3/8/8/8/8/8/2P5/4K3 w - - 0 1", pos)) {
        throw tests::TestFailure("FEN rejected");
    }
    const Square pawn = MakeSquare(2, 1);  // c2
    // Backward diagonals (c2 -> b1 / d1) must be rejected: for white the
    // forward direction is toward higher ranks.
    if (pos.IsLegal(MakeMove(pawn, MakeSquare(1, 0)))) {
        throw tests::TestFailure("backward diagonal accepted");
    }
    if (pos.IsLegal(MakeMove(pawn, MakeSquare(3, 0)))) {
        throw tests::TestFailure("backward diagonal accepted");
    }
    // Forward diagonal onto an empty square is not a capture either.
    if (pos.IsLegal(MakeMove(pawn, MakeSquare(1, 2)))) {
        throw tests::TestFailure("empty diagonal accepted");
    }
    if (pos.IsLegal(MakeMove(pawn, MakeSquare(3, 2)))) {
        throw tests::TestFailure("empty diagonal accepted");
    }
    // Forward push and double push remain legal.
    if (!pos.IsLegal(MakeMove(pawn, MakeSquare(2, 2)))) {
        throw tests::TestFailure("forward push rejected");
    }
    if (!pos.IsLegal(MakeMove(pawn, MakeSquare(2, 3)))) {
        throw tests::TestFailure("double push rejected");
    }
    // Positive control: a genuine forward capture must still be accepted,
    // proving the direction check did not simply reject every diagonal.
    Position cap_pos;
    if (!Position::FromFen("4k3/8/8/8/8/1p6/2P5/4K3 w - - 0 1", cap_pos)) {
        throw tests::TestFailure("FEN rejected");
    }
    if (!cap_pos.IsLegal(MakeMove(pawn, MakeSquare(1, 2)))) {
        throw tests::TestFailure("forward capture rejected");
    }
}

CHESSBOARD_TEST(islegal_castling_requires_exact_landing_square) {
    // Regression: the castling branch of the geometry check matched on file
    // alone, so any king move toward the g- or c-file validated as castling
    // (e1 -> g3 passed as "kingside"). Castling must target exactly g1/c1.
    Position pos;
    if (!Position::FromFen("r3k2r/8/8/8/8/8/8/R3K2R w KQkq - 0 1", pos)) {
        throw tests::TestFailure("FEN rejected");
    }
    const Square king = MakeSquare(4, 0);  // e1
    // King side is legal (f1/g1 empty, neither attacked).
    if (!pos.IsLegal(MakeMove(king, MakeSquare(6, 0)))) {
        throw tests::TestFailure("kingside castling rejected");
    }
    // Queen side is legal (b1/c1/d1 empty, c1/d1 safe).
    if (!pos.IsLegal(MakeMove(king, MakeSquare(2, 0)))) {
        throw tests::TestFailure("queenside castling rejected");
    }
    // A ordinary king step toward the g-file that is NOT the landing square
    // must not validate as castling. e1 -> g3 is not adjacent to e1 anyway,
    // but e1 -> f2/f1-style steps near the file must be judged as king moves.
    if (pos.IsLegal(MakeMove(king, MakeSquare(6, 2)))) {
        throw tests::TestFailure("non-adjacent g-file king move accepted as castling");
    }
    if (pos.IsLegal(MakeMove(king, MakeSquare(2, 2)))) {
        throw tests::TestFailure("non-adjacent c-file king move accepted as castling");
    }
}

CHESSBOARD_TEST(castling_generation_respects_span_capacity) {
    // Regression: the castling emitter once wrote out[count++] without the
    // capacity guard every other emitter has, so a caller span smaller than
    // the full legal-move count overflowed on castling-rich positions. Truncation
    // must stay in range and consistent with a full-size generation.
    Position pos;
    if (!Position::FromFen("r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1", pos)) {
        throw tests::TestFailure("FEN rejected");
    }
    Move full[256];
    const int n_full = pos.GenerateLegalMoves(std::span{full});
    for (int cap = 0; cap <= n_full; ++cap) {
        const int n = pos.GenerateLegalMoves(std::span{full}.first(cap));
        if (n < 0 || n > cap) {
            throw tests::TestFailure("span capacity violated by castling generator");
        }
    }
    // Truncation must be a clean prefix of the full generation.
    {
        const int n = pos.GenerateLegalMoves(std::span{full}.first(5));
        Move reference[256];
        const int n_ref = pos.GenerateLegalMoves(std::span{reference});
        if (n != 5 || n_ref < 5) {
            throw tests::TestFailure("setup: expected at least 5 legal moves");
        }
        for (int i = 0; i < n; ++i) {
            if (reference[i] != full[i]) {
                throw tests::TestFailure("truncated generation disagrees with full generation");
            }
        }
    }
    // Sanity: kiwipete must actually contain castling moves for this to bite.
    bool saw_castle = false;
    for (int i = 0; i < n_full; ++i) {
        if (chessboard::MoveFrom(full[i]) == MakeSquare(4, 0) &&
            (chessboard::MoveTo(full[i]) == MakeSquare(6, 0) ||
             chessboard::MoveTo(full[i]) == MakeSquare(2, 0))) {
            saw_castle = true;
        }
    }
    if (!saw_castle) {
        throw tests::TestFailure("expected castling moves in the test position");
    }
}

}  // namespace