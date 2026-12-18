// SAN output and input for Position: move-to-string and string-to-move.
// Both route through the legal-move list, so SAN can never disagree with the
// generator about what is playable.
#include "internal.hpp"

#include <string>

namespace chessboard {
namespace {


// --- SAN -------------------------------------------------------------------------

std::string MoveSuffix(const Position& pos, Move move) {
    // "+" for check, "#" for checkmate, "" otherwise. Evaluated on a scratch
    // copy so the caller's position is untouched.
    Position scratch = pos;
    Position::Frame frame;
    if (!scratch.MakeMove(move, frame, false)) return "";
    if (!scratch.IsInCheck()) return "";
    return scratch.HasLegalMove() ? "+" : "#";
}

// Discambiguates a piece move: returns the single-character qualifier (file,
// rank, or both) needed to separate `move` from same-type/same-dest siblings,
// or "" when the move is already unique.
std::string Disambiguate(const Position& pos, Move move) {
    Move buffer[256];
    const int n = pos.GenerateLegalMoves(std::span{buffer});
    const Square from = MoveFrom(move);
    const Square to = MoveTo(move);
    bool same_file = false;
    bool same_rank = false;
    for (int i = 0; i < n; ++i) {
        const Move other = buffer[i];
        if (SameMove(other, move)) continue;
        if (MoveTo(other) != to) continue;
        if (PieceKind(pos.At(MoveFrom(other))) != PieceKind(pos.At(from))) continue;
        if (MovePromotion(other) != MovePromotion(move)) continue;
        if (FileOf(MoveFrom(other)) == FileOf(from)) same_file = true;
        if (RankOf(MoveFrom(other)) == RankOf(from)) same_rank = true;
    }
    if (!same_file && !same_rank) return "";
    if (same_file && same_rank) {
        // Two candidates share both file and rank with the mover: impossible
        // in legal chess, but prefer the full square rather than guess.
        return SquareName(from);
    }
    // Standard preference: the file qualifies whenever it is unique; the rank
    // only steps in when the file is shared.
    if (same_file) return std::string(1, static_cast<char>('1' + RankOf(from)));
    return std::string(1, static_cast<char>('a' + FileOf(from)));
}

}  // namespace


std::string Position::ToSan(Move move) const {
    const Square from = MoveFrom(move);
    const Square to = MoveTo(move);
    const Piece mover = At(from);
    if (!ValidPiece(mover)) return "";

    std::string san;
    san.reserve(6);
    const PieceType kind = PieceKind(mover);
    const int file_delta = FileOf(to) - FileOf(from);

    // Castling has no piece letter and no disambiguation.
    if (kind == King && (file_delta == 2 || file_delta == -2)) {
        san = file_delta == 2 ? "O-O" : "O-O-O";
        return san + MoveSuffix(*this, move);
    }

    const bool capture = At(to) != 0 ||
                         (kind == Pawn && to == ep_square_);
    if (kind == Pawn) {
        if (capture) {
            san.push_back(static_cast<char>('a' + FileOf(from)));
            san.push_back('x');
        }
        san += SquareName(to);
        const PieceType promo = MovePromotion(move);
        if (promo != NoPieceType) {
            san.push_back('=');
            // PieceTypeName returns the lowercase letter; uppercase it with an
            // explicit char cast so no int->char narrowing is involved.
            san.push_back(static_cast<char>(PieceTypeName(promo)[0] - 'a' + 'A'));
        }
    } else {
        san.push_back(static_cast<char>(PieceTypeName(kind)[0] - 'a' + 'A'));
        san += Disambiguate(*this, move);
        if (capture) san.push_back('x');
        san += SquareName(to);
    }
    san += MoveSuffix(*this, move);
    return san;
}

MoveResult Position::PlaySan(std::string_view san, Position& out) const {
    // Strip optional trailing markers.
    while (!san.empty() && (san.back() == '+' || san.back() == '#' || san.back() == '!')) {
        san.remove_suffix(1);
    }
    if (san.empty()) return MoveResult::BadFen;

    // Castling, either spelling.
    Move castling_move = 0;
    if (san == "O-O" || san == "0-0") {
        castling_move = ::chessboard::MakeMove(KingSquare(SideToMove()), MakeSquare(6, SideToMove() == White ? 0 : 7));
    } else if (san == "O-O-O" || san == "0-0-0") {
        castling_move = ::chessboard::MakeMove(KingSquare(SideToMove()), MakeSquare(2, SideToMove() == White ? 0 : 7));
    }
    if (castling_move != 0) {
        Move buffer[256];
        const int n = GenerateLegalMoves(std::span{buffer});
        for (int i = 0; i < n; ++i) {
            if (SameMove(buffer[i], castling_move)) {
                out = *this;
                Position::Frame frame;
                if (!out.MakeMove(castling_move, frame, true)) return MoveResult::NotLegal;
                return MoveResult::Success;
            }
        }
        return MoveResult::NotLegal;
    }

    // Promotion suffix.
    PieceType promo = NoPieceType;
    std::size_t promo_eq = san.find('=');
    if (promo_eq != std::string_view::npos) {
        if (promo_eq + 2 > san.size()) return MoveResult::InvalidPromotion;
        const char p = san[promo_eq + 1];
        switch (p) {
            case 'Q': promo = Queen; break;
            case 'R': promo = Rook; break;
            case 'B': promo = Bishop; break;
            case 'N': promo = Knight; break;
            default: return MoveResult::InvalidPromotion;
        }
        san = san.substr(0, promo_eq);
    }

    if (san.size() < 2) return MoveResult::BadFen;
    // Destination square is always the last two characters.
    const int to_file = san[san.size() - 2] - 'a';
    const int to_rank = san[san.size() - 1] - '1';
    if (to_file < 0 || to_file > 7 || to_rank < 0 || to_rank > 7) return MoveResult::BadFen;
    const Square to = MakeSquare(to_file, to_rank);
    san.remove_suffix(2);

    // Optional piece letter (omitted for pawns), optional disambiguator,
    // optional capture marker.
    PieceType kind = Pawn;
    std::size_t body = 0;
    // Optional piece letter: one of N, B, R, Q, K (not a contiguous range).
    const char lead = san.empty() ? '\0' : san.front();
    if (lead == 'N' || lead == 'B' || lead == 'R' || lead == 'Q' || lead == 'K') {
        switch (san.front()) {
            case 'N': kind = Knight; break;
            case 'B': kind = Bishop; break;
            case 'R': kind = Rook; break;
            case 'Q': kind = Queen; break;
            case 'K': kind = King; break;
            default: return MoveResult::InvalidPromotion;
        }
        body = 1;
    }
    // Drop a leading 'x' if present (capture marker).
    while (body < san.size() && san[body] == 'x') ++body;
    std::string_view qualifiers = san.substr(body);

    // Match every legal move with the right kind, destination and promotion.
    Move buffer[256];
    const int n = GenerateLegalMoves(std::span{buffer});
    Move match = 0;
    int matches = 0;
    for (int i = 0; i < n; ++i) {
        const Move candidate = buffer[i];
        if (PieceKind(At(MoveFrom(candidate))) != kind) continue;
        if (MoveTo(candidate) != to) continue;
        if (MovePromotion(candidate) != promo) continue;
        if (!qualifiers.empty()) {
            const Square cfrom = MoveFrom(candidate);
            // Each qualifier character must match the corresponding part of
            // the candidate's origin square.
            bool ok = true;
            for (char q : qualifiers) {
                if (q >= 'a' && q <= 'h' && FileOf(cfrom) != q - 'a') ok = false;
                if (q >= '1' && q <= '8' && RankOf(cfrom) != q - '1') ok = false;
            }
            if (!ok) continue;
        }
        match = candidate;
        ++matches;
    }
    if (matches != 1) return MoveResult::NotLegal;

    out = *this;
    Position::Frame frame;
    if (!out.MakeMove(match, frame, true)) return MoveResult::NotLegal;
    return MoveResult::Success;
}

}  // namespace chessboard
