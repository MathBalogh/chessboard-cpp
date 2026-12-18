// Compile-and-run API sanity: every public entry point a downstream engine
// would touch must exist, link, and behave. This guards against accidental
// signature drift in the published headers -- the contract other engines build
// against. It compiles with -Werror, so a missing or changed symbol fails here
// before any consumer sees it.
#include <array>
#include <string>
#include <string_view>

#include "chessboard/core/bitboard.hpp"
#include "chessboard/core/board.hpp"
#include "chessboard/core/move.hpp"
#include "chessboard/core/pst.hpp"
#include "chessboard/core/types.hpp"
#include "harness.h"

using namespace chessboard;

namespace {

void ApiSurface(Position& pos) {
    // Construction
    Position a = Position::StartPosition();
    (void)a;
    Position b;
    bool ok = Position::FromFen("start", b);
    (void)ok;
    std::string fen = pos.ToFen();
    (void)fen;

    // Piece access
    Piece p = pos.At(MakeSquare(0, 0));
    (void)p;
    pos.Put(MakeSquare(0, 0), MakePiece(White, Pawn));
    pos.Clear(MakeSquare(0, 0));
    std::uint64_t bb = pos.Pieces(Queen);
    (void)bb;
    bb = pos.ByColor(Black);
    (void)bb;
    bb = pos.Occupancy();
    (void)bb;
    Square ks = pos.KingSquare(White);
    (void)ks;
    Color c = pos.Side();
    (void)c;
    c = pos.SideToMove();
    (void)c;
    pos.SetSideToMove(Black);
    std::uint32_t hc = pos.HalfmoveClock();
    (void)hc;
    std::uint32_t fn = pos.FullmoveNumber();
    (void)fn;
    std::uint32_t cr = pos.CastlingRights();
    (void)cr;
    // Public castling constants must match the documented bit layout.
    static_assert(Position::kCastleK == 1u && Position::kCastleQ == 2u &&
                      Position::kCastlek == 4u && Position::kCastleq == 8u,
                  "Castling bit layout changed; audit FEN code");
    if (Position::AnyRights != 0xFu) {
        throw tests::TestFailure("AnyRights should be all four rights");
    }
    pos.SetCastlingRights(Position::kCastleK | Position::kCastleq);
    if ((pos.CastlingRights() & ~Position::AnyRights) != 0) {
        throw tests::TestFailure("SetCastlingRights lost defined bits");
    }
    pos.SetCastlingRights(0xF);
    Square ep = pos.EnPassant();
    (void)ep;
    pos.SetEnPassant(NoSquare);

    // Hashing
    std::uint64_t key = pos.Key();
    (void)key;
    key = pos.ComputeKey();
    (void)key;

    // Movement
    bool legal = pos.IsLegal(MakeMove(MakeSquare(1, 1), MakeSquare(1, 3)));
    (void)legal;
    Move moves[256];
    int n = pos.GenerateLegalMoves(std::span{moves});
    (void)n;
    n = pos.GenerateCaptures(std::span{moves});
    (void)n;
    // Mailbox interop: [rank][file] arrays convert both ways losslessly.
    chessboard::Piece mailbox[8][8]{};
    mailbox[0][0] = MakePiece(White, Rook);   // A1.
    mailbox[7][7] = MakePiece(Black, King);   // H8.
    std::array<Piece, 64> flat{};
    SquaresFromMailbox(mailbox, flat);
    if (flat[0] != MakePiece(White, Rook) || flat[63] != MakePiece(Black, King)) {
        throw tests::TestFailure("mailbox -> flat conversion wrong");
    }
    chessboard::Piece mailbox2[8][8]{};
    SquaresToMailbox(flat, mailbox2);
    for (int r = 0; r < 8; ++r) {
        for (int f = 0; f < 8; ++f) {
            if (mailbox[r][f] != mailbox2[r][f]) {
                throw tests::TestFailure("flat -> mailbox round trip lost data");
            }
        }
    }
    if (MailboxIndex(MailboxRank(37), MailboxFile(37)) != 37) {
        throw tests::TestFailure("mailbox index/reverse mapping inconsistent");
    }

    // A span smaller than the move count must truncate, not overflow.
    Move tiny[4];
    const int truncated = pos.GenerateLegalMoves(std::span{tiny});
    if (truncated < 0 || truncated > 4) {
        throw tests::TestFailure("span capacity violated");
    }
    int cnt = pos.CountLegalMoves();
    (void)cnt;
    Position::Frame frame;
    bool made = pos.MakeMove(moves[0], frame);
    (void)made;
    pos.UnmakeMove(frame);
    bool has = pos.HasLegalMove();
    (void)has;
    bool chk = pos.IsInCheck();
    (void)chk;
    chk = pos.IsInCheck(White);
    (void)chk;
    bool ins = pos.IsInsufficientMaterial();
    (void)ins;

    // Evaluation + SEE
    int mat = pos.Material();
    (void)mat;
    int ph = pos.Phase();
    (void)ph;
    int ts = pos.TaperedScore();
    (void)ts;
    pos.RecomputeCaches();
    int see = pos.See(MakeMove(MakeSquare(1, 1), MakeSquare(1, 3)));
    (void)see;
    bool att = pos.IsAttacked(MakeSquare(4, 3), White);
    (void)att;

    // Serialization
    std::string san = pos.ToSan(moves[0]);
    (void)san;
    Position out;
    MoveResult res = pos.PlaySan("e4", out);
    (void)res;
    const char* name = MoveResultName(res);
    (void)name;

    // Value types
    std::string_view sv = SquareNameView(MakeSquare(0, 0));
    (void)sv;
    std::string sn = SquareName(MakeSquare(7, 7));
    (void)sn;
    const char* cn = ColorName(White);
    (void)cn;
    const char* pn = PieceTypeName(Knight);
    (void)pn;
}

CHESSBOARD_TEST(api_surface_links_and_runs) {
    Position pos = Position::StartPosition();
    ApiSurface(pos);
}

}  // namespace
