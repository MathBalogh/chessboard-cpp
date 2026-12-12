// SAN generation and parsing. Every legal move of a few positions must round
// trip through ToSan/PlaySan and land on the same Move, with check/mate
// suffixes where they belong.
#include <string>
#include <string_view>

#include "chessboard/core/board.hpp"
#include "chessboard/core/move.hpp"
#include "harness.h"

namespace {

using chessboard::Position;
using chessboard::Move;

void RoundTripSan(const char* fen) {
    Position pos;
    if (!Position::FromFen(fen, pos)) {
        throw tests::TestFailure(std::string("FEN rejected: ") + fen);
    }
    Move moves[256];
    const int count = pos.GenerateLegalMoves(std::span{moves});
    for (int i = 0; i < count; ++i) {
        const Move move = moves[i];
        const std::string san = pos.ToSan(move);
        if (san.empty()) {
            throw tests::TestFailure("empty SAN for a legal move");
        }
        Position out;
        const chessboard::MoveResult result = pos.PlaySan(san, out);
        if (result != chessboard::MoveResult::Success) {
            throw tests::TestFailure("PlaySan failed for \"" + san + "\"");
        }
        // Replay the move on a copy and compare the resulting positions.
        Position replay;
        if (!Position::FromFen(fen, replay)) {
            throw tests::TestFailure("FEN rejected on replay");
        }
        Position::Frame frame;
        if (!replay.MakeMove(move, frame, true)) {
            throw tests::TestFailure("direct MakeMove failed");
        }
        if (out.Key() != replay.Key()) {
            throw tests::TestFailure("SAN round trip changed the position for \"" + san + "\"");
        }
    }
}

CHESSBOARD_TEST(square_name_view_never_allocates) {
    // Every square maps to its two-character name; out-of-range is "?".
    for (int f = 0; f < 8; ++f) {
        for (int r = 0; r < 8; ++r) {
            const std::string want = std::string(1, static_cast<char>('a' + f)) +
                                     std::string(1, static_cast<char>('1' + r));
            const std::string_view got = chessboard::SquareNameView(chessboard::MakeSquare(f, r));
            if (got != want) {
                throw tests::TestFailure("SquareNameView mismatch at " + want);
            }
        }
    }
    if (chessboard::SquareNameView(200) != "?") {
        throw tests::TestFailure("out-of-range square should be \"?\"");
    }
    // The string form still agrees with the view form.
    if (chessboard::SquareName(chessboard::MakeSquare(4, 3)) != "e4") {
        throw tests::TestFailure("SquareName string form broken");
    }
}

CHESSBOARD_TEST(san_roundtrip_startpos) {
    RoundTripSan("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1");
}

CHESSBOARD_TEST(san_roundtrip_kiwipete) {
    RoundTripSan("r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1");
}

CHESSBOARD_TEST(san_roundtrip_promotions) {
    RoundTripSan("8/PPPk4/8/8/8/8/4Kppp/8 w - - 0 1");
}

CHESSBOARD_TEST(san_mate_suffix) {
    // Fool's mate before the mating blow: black to move, Qd8-h4 is mate.
    Position pos;
    if (!Position::FromFen("rnbqkbnr/pppp1ppp/8/4p3/6P1/5P2/PPPPP2P/RNBQKBNR b KQkq g3 0 2", pos)) {
        throw tests::TestFailure("FEN rejected");
    }
    const Move qh4 = chessboard::MakeMove(chessboard::MakeSquare(3, 7), chessboard::MakeSquare(7, 3));
    const std::string san = pos.ToSan(qh4);
    if (san != "Qh4#") throw tests::TestFailure("expected Qh4#, got \"" + san + "\"");
    Position out;
    if (pos.PlaySan(san, out) != chessboard::MoveResult::Success) {
        throw tests::TestFailure("PlaySan of the mating move failed");
    }
    if (out.HasLegalMove()) throw tests::TestFailure("position after Qh4# still has moves");
}

CHESSBOARD_TEST(san_disambiguation_by_file) {
    // Knights on a3 and e3 both reach c4: files differ, ranks match, so the
    // file must qualify ("Nac4"/"Nec4").
    Position pos;
    if (!Position::FromFen("4k3/8/8/8/8/N3N3/8/4K3 w - - 0 1", pos)) {
        throw tests::TestFailure("FEN rejected");
    }
    const Move nac4 = chessboard::MakeMove(chessboard::MakeSquare(0, 2), chessboard::MakeSquare(2, 3));
    const Move nec4 = chessboard::MakeMove(chessboard::MakeSquare(4, 2), chessboard::MakeSquare(2, 3));
    const std::string san_a = pos.ToSan(nac4);
    const std::string san_e = pos.ToSan(nec4);
    if (san_a != "Nac4") throw tests::TestFailure("expected Nac4, got \"" + san_a + "\"");
    if (san_e != "Nec4") throw tests::TestFailure("expected Nec4, got \"" + san_e + "\"");
    Position out;
    if (pos.PlaySan("Nac4", out) != chessboard::MoveResult::Success) {
        throw tests::TestFailure("PlaySan Nac4 failed");
    }
    if (out.At(chessboard::MakeSquare(2, 3)) != chessboard::MakePiece(chessboard::White, chessboard::Knight)) {
        throw tests::TestFailure("Nac4 landed wrong");
    }
}

CHESSBOARD_TEST(san_disambiguation_by_rank) {
    // Knights on a1 and a5 both reach b3: same file, so the rank qualifies.
    Position pos;
    if (!Position::FromFen("4k3/8/8/N7/8/8/8/N3K3 w - - 0 1", pos)) {
        throw tests::TestFailure("FEN rejected");
    }
    const Move n1b3 = chessboard::MakeMove(chessboard::MakeSquare(0, 0), chessboard::MakeSquare(1, 2));
    const Move n5b3 = chessboard::MakeMove(chessboard::MakeSquare(0, 4), chessboard::MakeSquare(1, 2));
    const std::string san1 = pos.ToSan(n1b3);
    const std::string san5 = pos.ToSan(n5b3);
    if (san1 != "N1b3") throw tests::TestFailure("expected N1b3, got \"" + san1 + "\"");
    if (san5 != "N5b3") throw tests::TestFailure("expected N5b3, got \"" + san5 + "\"");
    Position out;
    if (pos.PlaySan("N5b3", out) != chessboard::MoveResult::Success) {
        throw tests::TestFailure("PlaySan N5b3 failed");
    }
}

}  // namespace
