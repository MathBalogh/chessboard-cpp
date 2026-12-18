// FEN parsing and formatting for Position. The castling-right bits used by
// the validation below are declared in internal.hpp.
#include "internal.hpp"

#include <string>

namespace chessboard {


bool Position::FromFen(std::string_view fen, Position& out) {
    out = Position{};
    int rank = 7;
    int file = 0;
    int kings[2] = {0, 0};

    // Board part: ranks 8..1, files a..h, '/' between ranks.
    while (!fen.empty() && fen.front() != ' ') {
        const char c = fen.front();
        fen.remove_prefix(1);
        if (c == '/') {
            // A slash below rank 0 means a ninth rank; a slash mid-rank means
            // the row was not filled.
            if (rank < 0 || file != 8) return false;
            --rank;
            file = 0;
            continue;
        }
        if (rank < 0) return false;
        if (c >= '1' && c <= '8') {
            // A digit of N stands for N empty squares: the file counter must
            // advance by the full count, not by count-minus-one.
            file += c - '0';
            if (file > 8) return false;
            continue;
        }
        PieceType type = NoPieceType;
        switch (c) {
            case 'p': type = Pawn; break;
            case 'n': type = Knight; break;
            case 'b': type = Bishop; break;
            case 'r': type = Rook; break;
            case 'q': type = Queen; break;
            case 'k': type = King; break;
            case 'P': type = Pawn; break;
            case 'N': type = Knight; break;
            case 'B': type = Bishop; break;
            case 'R': type = Rook; break;
            case 'Q': type = Queen; break;
            case 'K': type = King; break;
            default: return false;
        }
        if (file > 7) return false;
        const Color color = (c >= 'A' && c <= 'Z') ? White : Black;
        const Square sq = MakeSquare(file, rank);
        out.squares_[sq] = MakePiece(color, type);
        if (type == King) {
            ++kings[color];
            out.king_sq_[color] = sq;
        }
        ++file;
    }
    // Eight ranks separated by seven slashes leave rank == 0; a trailing
    // slash or a ninth rank would have decremented it further.
    if (rank != 0 || kings[White] != 1 || kings[Black] != 1) return false;
    // Note: pawns on the first or last rank are deliberately tolerated. The
    // parser validates structure, not reachability -- the existing suite
    // round-trips surreal positions like "8/PPPk4/8/8/8/8/4Kppp/8" as a
    // ToFen/FromFen symmetry check, and rejecting them would break that
    // contract for no safety gain (nothing downstream trusts FEN plausibility
    // beyond what IsLegal already enforces per move).

    auto expect_space = [&]() {
        if (fen.empty() || fen.front() != ' ') return false;
        fen.remove_prefix(1);
        return !fen.empty();
    };

    // Field 1: side to move.
    if (!expect_space()) return false;
    if (fen.front() == 'w') {
        out.SetSideToMove(White);
    } else if (fen.front() == 'b') {
        out.SetSideToMove(Black);
    } else {
        return false;
    }
    fen.remove_prefix(1);

    // Field 2: castling rights ('-' or a subset of KQkq, each at most once).
    // An empty field (two consecutive spaces) is malformed, not "no rights".
    if (!expect_space()) return false;
    if (fen.front() == ' ') return false;
    if (fen.front() == '-') {
        fen.remove_prefix(1);
    } else {
        std::uint32_t rights = 0;
        bool seen[4] = {false, false, false, false};
        while (!fen.empty() && fen.front() != ' ') {
            const char c = fen.front();
            fen.remove_prefix(1);
            int bit = -1;
            switch (c) {
                case 'K': bit = 0; break;
                case 'Q': bit = 1; break;
                case 'k': bit = 2; break;
                case 'q': bit = 3; break;
                default: return false;
            }
            if (seen[bit]) return false;
            seen[bit] = true;
            rights |= (1u << static_cast<unsigned>(bit));
        }
        // A listed right requires king and rook at their home squares.
        const Square wk = out.king_sq_[White];
        const Square bk = out.king_sq_[Black];
        if ((rights & kCastleK) &&
            !(wk == MakeSquare(4, 0) && out.At(MakeSquare(7, 0)) == MakePiece(White, Rook)))
            return false;
        if ((rights & kCastleQ) &&
            !(wk == MakeSquare(4, 0) && out.At(MakeSquare(0, 0)) == MakePiece(White, Rook)))
            return false;
        if ((rights & kCastlek) &&
            !(bk == MakeSquare(4, 7) && out.At(MakeSquare(7, 7)) == MakePiece(Black, Rook)))
            return false;
        if ((rights & kCastleq) &&
            !(bk == MakeSquare(4, 7) && out.At(MakeSquare(0, 7)) == MakePiece(Black, Rook)))
            return false;
        out.castling_ = rights;
    }

    // Field 3: en passant target ('-' or a square name on rank 3 or 6).
    if (!expect_space()) return false;
    if (fen.front() == '-') {
        fen.remove_prefix(1);
    } else {
        if (fen.size() < 2) return false;
        const int f = fen[0] - 'a';
        const int r = fen[1] - '1';
        if (f < 0 || f > 7 || r < 0 || r > 7) return false;
        const Square ep = MakeSquare(f, r);
        // Whether a capture onto the target actually exists is checked by the
        // move generator; FEN parsing only requires plausibility.
        if (RankOf(ep) != 2 && RankOf(ep) != 5) return false;
        out.ep_square_ = ep;
        fen.remove_prefix(2);
    }

    // Fields 4+5: halfmove clock and fullmove number.
    if (!expect_space()) return false;
    if (fen.front() < '0' || fen.front() > '9') return false;
    unsigned value = 0;
    while (!fen.empty() && fen.front() >= '0' && fen.front() <= '9') {
        value = value * 10 + static_cast<unsigned>(fen.front() - '0');
        fen.remove_prefix(1);
        if (value > 1000) return false;
    }
    out.halfmove_clock_ = value;
    if (!expect_space()) return false;
    if (fen.front() < '0' || fen.front() > '9') return false;
    value = 0;
    while (!fen.empty() && fen.front() >= '0' && fen.front() <= '9') {
        value = value * 10 + static_cast<unsigned>(fen.front() - '0');
        fen.remove_prefix(1);
        if (value == 0 || value > 10000) return false;
    }
    out.fullmove_number_ = value;
    // Nothing may follow the fullmove number except optional trailing spaces;
    // junk like "... 1 5 x" is a malformed FEN, not a lenient one.
    while (!fen.empty() && fen.front() == ' ') fen.remove_prefix(1);
    if (!fen.empty()) return false;

    out.RecomputeCaches();
    return true;
}

std::string Position::ToFen() const {
    std::string fen;
    fen.reserve(100);
    for (int rank = 7; rank >= 0; --rank) {
        int empty = 0;
        for (int file = 0; file < 8; ++file) {
            const Piece piece = squares_[MakeSquare(file, rank)];
            if (piece == 0) {
                ++empty;
                continue;
            }
            if (empty > 0) {
                fen.push_back(static_cast<char>('0' + empty));
                empty = 0;
            }
            char c = PieceTypeName(PieceKind(piece))[0];
            if (PieceColor(piece) == White) {
                c = static_cast<char>(c - 'a' + 'A');
            }
            fen.push_back(c);
        }
        if (empty > 0) fen.push_back(static_cast<char>('0' + empty));
        if (rank > 0) fen.push_back('/');
    }
    fen.push_back(' ');
    fen.push_back(SideToMove() == White ? 'w' : 'b');
    fen.push_back(' ');
    if (castling_ == 0) {
        fen.push_back('-');
    } else {
        if (castling_ & kCastleK) fen.push_back('K');
        if (castling_ & kCastleQ) fen.push_back('Q');
        if (castling_ & kCastlek) fen.push_back('k');
        if (castling_ & kCastleq) fen.push_back('q');
    }
    fen.push_back(' ');
    if (ep_square_ == NoSquare) {
        fen.push_back('-');
    } else {
        fen += SquareName(ep_square_);
    }
    fen.push_back(' ');
    fen += std::to_string(halfmove_clock_);
    fen.push_back(' ');
    fen += std::to_string(fullmove_number_);
    return fen;
}

}  // namespace chessboard
