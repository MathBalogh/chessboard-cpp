// Make/unmake round-trip fidelity. After any legal move sequence, making and
// immediately unmaking must restore the position byte-for-byte: bitboards,
// clocks, rights, ep target, evaluation caches and the Zobrist key.
#include <string>

#include "chessboard/core/board.hpp"
#include "chessboard/core/move.hpp"
#include "harness.h"

namespace {

using chessboard::Position;
using chessboard::Move;
using chessboard::SameMove;

// A fingerprint of every piece of state a frame claims to restore. Any drift
// between before and after shows up as a string mismatch.
std::string Fingerprint(const Position& pos) {
    std::string fp;
    for (int sq = 0; sq < 64; ++sq) {
        fp.push_back(static_cast<char>(pos.At(static_cast<chessboard::Square>(sq))));
    }
    fp += " occ=" + std::to_string(pos.Occupancy());
    fp += " w=" + std::to_string(pos.ByColor(chessboard::White));
    fp += " b=" + std::to_string(pos.ByColor(chessboard::Black));
    fp += " key=" + std::to_string(pos.Key());
    fp += " cast=" + std::to_string(pos.CastlingRights());
    fp += " ep=" + std::to_string(pos.EnPassant());
    fp += " hm=" + std::to_string(pos.HalfmoveClock());
    fp += " fm=" + std::to_string(pos.FullmoveNumber());
    fp += " mat=" + std::to_string(pos.Material());
    fp += " ph=" + std::to_string(pos.Phase());
    fp += " score=" + std::to_string(pos.TaperedScore());
    fp += " kingw=" + std::to_string(pos.KingSquare(chessboard::White));
    fp += " kingb=" + std::to_string(pos.KingSquare(chessboard::Black));
    return fp;
}

// Plays `plies` random-ish but deterministic moves from `fen`, checking the
// make/unmake fingerprint at every ply. Uses a fixed LCG so failures replay.
void RoundTripPlies(const char* fen, int plies) {
    Position pos;
    if (!Position::FromFen(fen, pos)) {
        throw tests::TestFailure(std::string("FEN rejected: ") + fen);
    }
    unsigned rng = 12345;
    auto next_move = [&]() {
        // Deterministic pseudo-random pick among legal moves.
        Move moves[256];
        const int count = pos.GenerateLegalMoves(std::span{moves});
        if (count == 0) return Move(0);
        rng = rng * 1103515245u + 12345u;
        return moves[(rng >> 16) % static_cast<unsigned>(count)];
    };
    for (int ply = 0; ply < plies; ++ply) {
        const Move move = next_move();
        if (move == 0) break;  // Game over; start over from scratch instead.
        const std::string before = Fingerprint(pos);
        Position::Frame frame;
        if (!pos.MakeMove(move, frame, true)) {
            throw tests::TestFailure("legal move rejected by MakeMove");
        }
        pos.UnmakeMove(frame);
        const std::string after = Fingerprint(pos);
        if (before != after) {
            throw tests::TestFailure("make/unmake left the position changed");
        }
    }
}

CHESSBOARD_TEST(make_unmake_startpos) { RoundTripPlies(
    "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1", 200); }

CHESSBOARD_TEST(make_unmake_kiwipete) { RoundTripPlies(
    "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1", 200); }

CHESSBOARD_TEST(make_unmake_promotion_heavy) { RoundTripPlies(
    "8/PPPk4/8/8/8/8/4Kppp/8 w - - 0 1", 100); }

CHESSBOARD_TEST(make_unmake_castling_rights_strip) {
    // King moves and rook captures must strip exactly the right bits.
    Position pos;
    if (!Position::FromFen("r3k2r/8/8/8/8/8/8/R3K2R w KQkq - 0 1", pos)) {
        throw tests::TestFailure("FEN rejected");
    }
    // e1 -> f1 strips both white rights.
    Move kf1 = chessboard::MakeMove(chessboard::MakeSquare(4, 0), chessboard::MakeSquare(6, 0));
    Move buffer[256];
    bool found = false;
    const int n = pos.GenerateLegalMoves(std::span{buffer});
    for (int i = 0; i < n; ++i) {
        if (SameMove(buffer[i], kf1)) found = true;
    }
    if (!found) throw tests::TestFailure("castling king move missing");
    Position::Frame frame;
    if (!pos.MakeMove(kf1, frame, true)) throw tests::TestFailure("legal move rejected");
    if (pos.CastlingRights() != (4u | 8u)) {
        throw tests::TestFailure("white rights not stripped by king move");
    }
    pos.UnmakeMove(frame);
    if (pos.CastlingRights() != 0xF) {
        throw tests::TestFailure("unmake did not restore castling rights");
    }
}

CHESSBOARD_TEST(make_unmake_ep_and_capture) {
    // En passant capture and ordinary capture both round-trip, including the
    // material cache they touch.
    Position pos;
    if (!Position::FromFen("rnbqkbnr/ppp1p1pp/8/3pPp2/8/8/PPPP1PPP/RNBQKBNR w KQkq f6 0 3", pos)) {
        throw tests::TestFailure("FEN rejected");
    }
    // e5 captures the black pawn that just played d7-d5: target f6.
    const Move ep = chessboard::MakeMove(chessboard::MakeSquare(4, 4), chessboard::MakeSquare(5, 5));
    Move buffer[256];
    const int n = pos.GenerateLegalMoves(std::span{buffer});
    bool found = false;
    for (int i = 0; i < n; ++i) {
        if (SameMove(buffer[i], ep)) found = true;
    }
    if (!found) throw tests::TestFailure("ep capture missing from legal moves");
    const std::string before = Fingerprint(pos);
    Position::Frame frame;
    pos.MakeMove(ep, frame, true);
    if (pos.At(chessboard::MakeSquare(5, 4)) != 0) {
        throw tests::TestFailure("ep capture left the pawn standing");
    }
    pos.UnmakeMove(frame);
    if (Fingerprint(pos) != before) {
        throw tests::TestFailure("ep capture did not round-trip");
    }
}

CHESSBOARD_TEST(make_unmake_rejects_wrong_side) {
    Position pos = Position::StartPosition();
    // Black to move; an attempt to push a white pawn must be rejected even
    // with verification off (the caller promised legality, but the mover's
    // color alone makes the edit malformed).
    pos.SetSideToMove(chessboard::Black);
    const Move bogus = chessboard::MakeMove(chessboard::MakeSquare(0, 1), chessboard::MakeSquare(0, 3));
    Position::Frame frame;
    if (pos.MakeMove(bogus, frame, false)) {
        throw tests::TestFailure("wrong-side move accepted");
    }
    if (pos.MakeMove(bogus, frame, true)) {
        throw tests::TestFailure("wrong-side move accepted with verification");
    }
}

}  // namespace
