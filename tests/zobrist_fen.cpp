// Zobrist incremental hashing and FEN round-trips. The key must change with
// every board mutation that matters, survive make/unmake exactly, and agree
// with a from-scratch recomputation at every step of a game.
#include <cstdio>
#include <string>

#include "chessboard/core/board.hpp"
#include "chessboard/core/move.hpp"
#include "harness.h"

namespace {

using chessboard::Position;
using chessboard::Move;

Position Load(const char* fen) {
    Position pos;
    if (!Position::FromFen(fen, pos)) {
        throw tests::TestFailure(std::string("FEN rejected: ") + fen);
    }
    return pos;
}

CHESSBOARD_TEST(zobrist_incremental_matches_scratch) {
    const char* fens[] = {
        "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1",
        "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1",
        "8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1",
        "rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq e3 0 1",
        "8/PPPk4/8/8/8/8/4Kppp/8 w - - 0 1",
    };
    for (const char* fen : fens) {
        Position pos = Load(fen);
        if (pos.Key() != pos.ComputeKey()) {
            throw tests::TestFailure("key mismatch after FEN parse");
        }
        // Play every legal move; each daughter position must hash identically
        // incrementally and from scratch.
        Move moves[256];
        const int count = pos.GenerateLegalMoves(std::span{moves});
        for (int i = 0; i < count; ++i) {
            Position child = pos;
            Position::Frame frame;
            if (!child.MakeMove(moves[i], frame, true)) continue;
            if (child.Key() != child.ComputeKey()) {
                throw tests::TestFailure("incremental key drifted after a move");
            }
        }
    }
}

CHESSBOARD_TEST(zobrist_side_and_castling_change_key) {
    Position pos = Load("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1");
    const std::uint64_t white_key = pos.Key();
    pos.SetSideToMove(chessboard::Black);
    if (pos.Key() == white_key) throw tests::TestFailure("side-to-move not hashed");
    pos.SetSideToMove(chessboard::White);
    if (pos.Key() != white_key) throw tests::TestFailure("side restore broke key");

    pos.SetCastlingRights(0);
    if (pos.Key() == white_key) throw tests::TestFailure("castling rights not hashed");
}

CHESSBOARD_TEST(zobrist_ep_file_hashed) {
    // Two positions differing only in which file the ep target sits on must
    // differ even though the boards are identical.
    Position a = Load("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq d6 0 1");
    Position b = Load("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq e6 0 1");
    if (a.Key() == b.Key()) throw tests::TestFailure("ep file not hashed");
    // ToFen must reflect the ep square, so the two FENs must differ.
    const std::string fa = a.ToFen(), fb = b.ToFen();
    if (fa == fb) throw tests::TestFailure("ToFen should reflect ep square");
}

CHESSBOARD_TEST(fen_roundtrip) {
    const char* fens[] = {
        "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1",
        "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1",
        "8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1",
        "rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq e3 0 1",
        "8/PPPk4/8/8/8/8/4Kppp/8 w - - 0 1",
        "4k3/8/8/8/8/8/8/4K2R w K - 12 40",
    };
    for (const char* fen : fens) {
        Position pos = Load(fen);
        const std::string out = pos.ToFen();
        if (out != fen) {
            throw tests::TestFailure("ToFen mismatch: got \"" + out + "\", want \"" + fen + "\"");
        }
        // Re-parsing the output must reproduce the same position.
        Position reparsed = Load(out.c_str());
        if (reparsed.Key() != pos.Key()) {
            throw tests::TestFailure("FEN round trip changed the position");
        }
    }
}

CHESSBOARD_TEST(fen_rejects_bad_input) {
    const char* bad[] = {
        "",                                                                   // empty
        "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR x KQkq - 0 1",          // side char
        "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w XQkq - 0 1",          // bogus right
        "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0",            // missing field
        "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBN w KQkq - 0 1",           // one king short
        "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w QQkk - 0 1",          // duplicated right
        "4k3/8/8/8/8/8/8/4K3 w Kx - 0 1",                                    // right without its rook
        "8/8/8/8/8/8/4K3/8 w - - 0 1",                                      // no black king
        "4k3/8/8/8/8/8/8/3KK3 w - - 0 1",                                    // two white kings
        "4k3/8/8/8/8/8/8/8/4K3 w - - 0 1",                                  // nine ranks
        "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1 junk",     // trailing junk
        "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1 5",        // extra field
        "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w  - 0 1",              // empty castling field
    };
    Position pos;
    for (const char* fen : bad) {
        if (Position::FromFen(fen, pos)) {
            throw tests::TestFailure(std::string("accepted bad FEN: ") + fen);
        }
    }
}

CHESSBOARD_TEST(fen_accepts_trailing_spaces_only) {
    // The hardening above rejects trailing junk; a single trailing space (or
    // several) is still tolerated, and ordinary FENs keep parsing.
    Position pos;
    if (!Position::FromFen("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1 ", pos)) {
        throw tests::TestFailure("trailing space rejected");
    }
    if (!Position::FromFen("4k3/8/8/8/8/8/8/4K3 w - - 0 1   ", pos)) {
        throw tests::TestFailure("multiple trailing spaces rejected");
    }
    // Surreal-but-structural positions stay parseable: the parser validates
    // structure, not reachability (pawns on back ranks included).
    if (!Position::FromFen("4k3/8/8/8/8/8/8/Q3K3 w - - 0 1", pos)) {
        throw tests::TestFailure("queen on back rank rejected");
    }
    if (!Position::FromFen("P7/8/8/8/8/8/8/4K1k w - - 0 1", pos)) {
        throw tests::TestFailure("pawn on last rank rejected");
    }
}

}  // namespace
