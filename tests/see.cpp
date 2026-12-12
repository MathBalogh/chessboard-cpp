// Static exchange evaluation: what a capture sequence nets for the mover.
// These pin the documented semantics -- weakest-first recaptures, x-ray
// occupancy (a captured pawn must leave the occupancy for attacker geometry),
// and the deliberate exclusion of the king from attacker lists.
#include <string>

#include "chessboard/core/board.hpp"
#include "chessboard/core/move.hpp"
#include "harness.h"

namespace {

using chessboard::Position;
using chessboard::Queen;
using chessboard::MakeSquare;
using chessboard::MakeMove;
using tests::ExpectEqInt;

Position Load(const char* fen) {
    Position pos;
    if (!Position::FromFen(fen, pos)) throw tests::TestFailure("FEN rejected");
    return pos;
}

CHESSBOARD_TEST(see_hanging_piece_wins_full_value) {
    // Qxe2 takes a completely undefended rook: nothing can recapture.
    const Position pos = Load("4k3/8/8/8/4Q3/8/4r3/4K3 w - - 0 1");
    ExpectEqInt(pos.See(MakeMove(MakeSquare(4, 3), MakeSquare(4, 1))), 500,
                "hanging rook should win its full value");
    // e4 takes a hanging knight on d5: nets the knight's value.
    const Position pos2 = Load("4k3/8/8/3n4/4P3/8/8/4K3 w - - 0 1");
    ExpectEqInt(pos2.See(MakeMove(MakeSquare(4, 3), MakeSquare(3, 4))), 320,
                "hanging knight should win the knight's value");
}

CHESSBOARD_TEST(see_recaptures_net_out) {
    // e4xd5, then ...exd5 recaptures: an even pawn trade, net zero.
    const Position pos = Load("4k3/8/4p3/3p4/4P3/8/8/4K3 w - - 0 1");
    ExpectEqInt(pos.See(MakeMove(MakeSquare(4, 3), MakeSquare(3, 4))), 0,
                "recaptured pawn trade should net zero");
    // Same shape but no recapture available: the pawn is simply won.
    const Position pos2 = Load("4k3/8/8/3p4/4P3/8/8/4K3 w - - 0 1");
    ExpectEqInt(pos2.See(MakeMove(MakeSquare(4, 3), MakeSquare(3, 4))), 100,
                "undefended pawn capture should win a pawn");
}

CHESSBOARD_TEST(see_losing_captures_are_floored_at_zero) {
    // Nxe5 wins a pawn, but ...dxe5 recaptures the knight -- the exchange is
    // a piece down for a pawn. SEE reports the *realized* value of choosing
    // the capture, floored at zero: a player facing this would simply decline,
    // so the sequence never reads as a negative number.
    const Position pos = Load("4k3/8/3p4/3p4/8/5N2/8/4K3 w - - 0 1");
    ExpectEqInt(pos.See(MakeMove(MakeSquare(5, 2), MakeSquare(4, 4))), 0,
                "a losing capture should floor at zero, not win the pawn");
    // Contrast: the same knight capture where nothing recaptures wins clean.
    const Position pos2 = Load("4k3/8/8/4p3/8/5N2/8/4K3 w - - 0 1");
    ExpectEqInt(pos2.See(MakeMove(MakeSquare(5, 2), MakeSquare(4, 4))), 100,
                "undefended pawn capture should still win the pawn");
}

CHESSBOARD_TEST(see_king_excluded_from_recaptures) {
    // Documented bias: the king never counts as an attacker or recapturer,
    // so a capture defended only by the king reads optimistically. Qh1xd2
    // takes a rook "defended" only by the black king: SEE says 500.
    const Position pos = Load("4k3/8/8/8/8/8/3r4/4K2Q w - - 0 1");
    ExpectEqInt(pos.See(MakeMove(MakeSquare(7, 0), MakeSquare(3, 1))), 500,
                "king-defended capture should read optimistically");
}

CHESSBOARD_TEST(see_en_passant_and_xray_occupancy) {
    // Plain e.p.: exd6 wins the hidden pawn; nothing recaptures.
    const Position ep = Load("4k3/8/8/3pP3/8/8/8/4K3 w - d6 0 1");
    ExpectEqInt(ep.See(MakeMove(MakeSquare(4, 4), MakeSquare(3, 5))), 100,
                "en passant should win the hidden pawn");
    // X-ray occupancy: a black rook on d4 "defends" d6 only through the
    // square the e.p. pawn occupies. SEE must remove that hidden pawn from
    // the occupancy, or the rook's ray stays blocked and the capture reads
    // as safely winning a pawn instead of an even trade.
    const Position xr = Load("4k3/8/8/3pP3/3r4/8/8/4K3 w - d6 0 1");
    ExpectEqInt(xr.See(MakeMove(MakeSquare(4, 4), MakeSquare(3, 5))), 0,
                "rook behind the ep pawn must recapture once occupancy clears");
}

CHESSBOARD_TEST(see_promotion_capture_banks_target_value) {
    // e7xf8=Q+ takes a rook; the black king does not count as the new
    // queen's recapturer, so the gain stays at the rook's value.
    const Position promo = Load("5rk1/4P3/8/8/8/8/8/4K3 w - - 0 1");
    ExpectEqInt(promo.See(MakeMove(MakeSquare(4, 6), MakeSquare(5, 7), Queen)), 500,
                "promotion capture should bank the target's value");
    // A quiet promotion to an empty square is not a capture: zero.
    const Position quiet = Load("4k3/4P3/8/8/8/8/8/4K3 w - - 0 1");
    ExpectEqInt(quiet.See(MakeMove(MakeSquare(4, 6), MakeSquare(4, 7))), 0,
                "quiet promotion has no exchange value");
}

CHESSBOARD_TEST(see_non_capture_is_zero) {
    const Position pos = Load("4k3/8/8/8/8/4Q3/8/4K3 w - - 0 1");
    ExpectEqInt(pos.See(MakeMove(MakeSquare(4, 2), MakeSquare(4, 3))), 0,
                "quiet moves have no exchange value");
}

}  // namespace
