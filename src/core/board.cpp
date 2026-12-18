// Position implementation: Zobrist hashing, make/unmake, legality, terminal
// states, evaluation caches and SEE. FEN and SAN formatting live in fen.cpp /
// san.cpp; move geometry lives here. Everything is allocation-free on the hot
// path; the only heap use is std::string returns for FEN/SAN formatting.
#include "internal.hpp"

#include <algorithm>
#include <array>

#include "chessboard/core/pst.hpp"

namespace chessboard {

// --- Zobrist key table ---------------------------------------------------------
// The one definition of the struct declared in internal.hpp; seeded from a
// fixed constant so every process agrees without embedding a table.
const ZobristKeys kZobrist{};

// --- Piece-square table selection ----------------------------------------------
// Canonical tables live in pst.hpp; this switch is the single lookup point.
const int* PstTable(PieceType type, bool endgame) {
    switch (type) {
        case Pawn:   return endgame ? pst::kPawnEg : pst::kPawnMg;
        case Knight: return endgame ? pst::kKnightEg : pst::kKnightMg;
        case Bishop: return endgame ? pst::kBishopEg : pst::kBishopMg;
        case Rook:   return endgame ? pst::kRookEg : pst::kRookMg;
        case Queen:  return endgame ? pst::kQueenEg : pst::kQueenMg;
        case King:   return endgame ? pst::kKingEg : pst::kKingMg;
        default:     return pst::kPawnEg;
    }
}

const char* MoveResultName(MoveResult result) {
    switch (result) {
        case MoveResult::Success: return "Success";
        case MoveResult::NotLegal: return "NotLegal";
        case MoveResult::NoPieceOnFrom: return "NoPieceOnFrom";
        case MoveResult::InvalidPromotion: return "InvalidPromotion";
        case MoveResult::BadFen: return "BadFen";
    }
    return "?";
}

Position Position::StartPosition() {
    Position pos;
    // Lowercase local name: .clang-tidy's identifier-naming rules expect
    // camelBack for locals (the kPrefix is reserved for constants).
    static const char* start_fen =
        "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";
    FromFen(start_fen, pos);
    return pos;
}

std::uint64_t KeyPiece(Piece piece, Square sq) {
    return kZobrist.piece[piece][sq];
}

std::uint64_t Position::ComputeKey() const {
    std::uint64_t key = 0;
    for (int sq = 0; sq < 64; ++sq) {
        if (squares_[sq] != 0) key ^= KeyPiece(squares_[sq], static_cast<Square>(sq));
    }
    if (side_ != 0) key ^= kZobrist.side;
    key ^= kZobrist.castling[castling_ & 0xFu];
    if (ep_square_ != NoSquare) key ^= kZobrist.ep_file[FileOf(ep_square_)];
    return key;
}

bool Position::IsRepetition(std::uint64_t key, const RepetitionRing& ring, int times) {
    return CountKey(key, ring) >= times;
}

int Position::CountKey(std::uint64_t key, const RepetitionRing& ring) {
    // Only the filled window matters: before the ring wraps, slots beyond
    // `head` (or everything, while count < kMaxSlots) are still zero-filled.
    const int scanned = ring.count < RepetitionRing::kMaxSlots ? ring.head : ring.count;
    int hits = 0;
    for (int i = 0; i < scanned; ++i) {
        if (ring.slots[i] == key) ++hits;
    }
    return hits;
}

void Position::UpdateCastlingHash(std::uint32_t old_rights, std::uint32_t new_rights) {
    if (old_rights == new_rights) return;
    key_ ^= kZobrist.castling[old_rights & 0xFu];
    key_ ^= kZobrist.castling[new_rights & 0xFu];
}

void Position::UpdateEpKey(Square old_ep, Square new_ep) {
    if (old_ep == new_ep) return;
    if (old_ep != NoSquare) key_ ^= kZobrist.ep_file[FileOf(old_ep)];
    if (new_ep != NoSquare) key_ ^= kZobrist.ep_file[FileOf(new_ep)];
}

// Public setters keep the Zobrist key in sync; silent divergence between the
// two would make every incremental hash comparison lie.
void Position::SetSideToMove(Color color) {
    const std::uint8_t next = color == Black ? 1u : 0u;
    if (next == side_) return;
    key_ ^= kZobrist.side;
    side_ = next;
}

void Position::SetCastlingRights(std::uint32_t rights) {
    // Bits outside the four defined rights are masked off; 0xFu keeps the
    // mask unsigned for the bitwise-op checkers.
    UpdateCastlingHash(castling_, rights & 0xFu);
    castling_ = rights & 0xFu;
}

void Position::SetEnPassant(Square sq) { UpdateEpKey(ep_square_, sq); ep_square_ = sq; }

// --- Evaluation cache ---------------------------------------------------------
// Both helpers add or subtract one piece's material and PST contribution.
// `sign` is +1 when placing and -1 when lifting a piece; white-minus-black
// scores flip sign with piece color.
void Position::AddPieceEval(Square sq, Piece piece, int sign) {
    const PieceType type = PieceKind(piece);
    const int color_sign = PieceColor(piece) == White ? 1 : -1;
    material_ += sign * color_sign * pst::kMaterial[type];
    phase_ += sign * pst::kPhaseWeight[type];
    const int pst_index = PieceColor(piece) == White ? sq : Mirror(sq);
    // The PST tables hold positional bonuses only; the piece's material value
    // is part of both game phases so TaperedScore() stays a full evaluation.
    mg_score_ += sign * color_sign * (pst::kMaterial[type] + PstTable(type, false)[pst_index]);
    eg_score_ += sign * color_sign * (pst::kMaterial[type] + PstTable(type, true)[pst_index]);
}

void Position::RemovePieceEval(Square sq, Piece piece, int sign) {
    AddPieceEval(sq, piece, -sign);
}

void Position::RecomputeCaches() {
    std::memset(type_bb_, 0, sizeof(type_bb_));
    color_bb_[White] = 0;
    color_bb_[Black] = 0;
    occupancy_ = 0;
    king_sq_[White] = NoSquare;
    king_sq_[Black] = NoSquare;
    material_ = 0;
    phase_ = 0;
    mg_score_ = 0;
    eg_score_ = 0;
    for (int sq = 0; sq < 64; ++sq) {
        const Piece piece = squares_[sq];
        if (!ValidPiece(piece)) continue;
        const Square s = static_cast<Square>(sq);
        const Color color = PieceColor(piece);
        const PieceType type = PieceKind(piece);
        type_bb_[type] |= SquareBit(s);
        color_bb_[color] |= SquareBit(s);
        occupancy_ |= SquareBit(s);
        if (type == King) king_sq_[color] = s;
        AddPieceEval(s, piece, 1);
    }
    // castling_, halfmove_clock_, fullmove_number_ and ep_square_ are not
    // derivable from the board; callers keep their own values across a rebuild.
    key_ = ComputeKey();
}

void Position::Put(Square sq, Piece piece) {
    const Piece old = squares_[sq];
    if (old != 0) RemovePieceEval(sq, old, 1);
    squares_[sq] = piece;
    if (!ValidPiece(piece)) return;
    AddPieceEval(sq, piece, 1);
    const Color color = PieceColor(piece);
    const PieceType type = PieceKind(piece);
    type_bb_[type] |= SquareBit(sq);
    color_bb_[color] |= SquareBit(sq);
    occupancy_ |= SquareBit(sq);
    if (type == King) king_sq_[color] = sq;
}

void Position::Clear(Square sq) {
    const Piece old = squares_[sq];
    if (!ValidPiece(old)) return;
    RemovePieceEval(sq, old, 1);
    squares_[sq] = 0;
    const Color color = PieceColor(old);
    const PieceType type = PieceKind(old);
    type_bb_[type] &= ~SquareBit(sq);
    color_bb_[color] &= ~SquareBit(sq);
    occupancy_ &= ~SquareBit(sq);
    if (type == King && king_sq_[color] == sq) king_sq_[color] = NoSquare;
}

// Applies `move`, recording everything UnmakeMove needs into `frame`.
// With verify=true the move's legality is checked first; otherwise the caller
// guarantees it (hot path). Returns false on malformed input (no piece
// on the origin square or wrong side to move).
bool Position::MakeMove(Move move, Frame& frame, bool verify) {
    if (verify && !IsLegal(move)) return false;
    const Square from = MoveFrom(move);
    const Square to = MoveTo(move);
    const Color us = SideToMove();
    const Color them = Opposite(us);
    const Piece mover = At(from);
    // No piece on the origin square, or a piece that is not ours to move,
    // makes the move malformed regardless of verification.
    if (!ValidPiece(mover) || PieceColor(mover) != us) return false;

    // Save the complete undo record. UnmakeMove restores from this struct, so
    // every mutation below must also land in `frame`.
    frame = Frame{};
    frame.move = move;
    frame.key = key_;
    for (int i = 0; i < 7; ++i) frame.type_bb[i] = type_bb_[i];
    frame.color_bb[0] = color_bb_[0];
    frame.color_bb[1] = color_bb_[1];
    frame.occupancy = occupancy_;
    frame.castling = castling_;
    frame.halfmove_clock = halfmove_clock_;
    frame.fullmove_number = fullmove_number_;
    frame.ep_square = ep_square_;
    frame.material = material_;
    frame.phase = phase_;
    frame.mg_score = mg_score_;
    frame.eg_score = eg_score_;

    // What was captured: a normal capture, or an en passant pawn.
    const PieceType kind = PieceKind(mover);
    Piece captured = 0;
    Square captured_square = NoSquare;
    if (At(to) != 0 && PieceColor(At(to)) != us) {
        captured = At(to);
        captured_square = to;
    } else if (kind == Pawn && to == ep_square_) {
        captured = MakePiece(them, Pawn);
        captured_square = static_cast<Square>(us == White ? to - 8 : to + 8);
    }
    frame.captured_piece = captured;
    frame.captured_square = captured_square;
    const bool is_capture = captured != 0;

    // Promotion piece, or the mover itself. Generation always tags promotion
    // ranks; an untagged promotion defaults to a queen rather than corrupting
    // the board with a pawn standing on the last rank.
    const PieceType promo = MovePromotion(move);
    Piece placed = mover;
    if (kind == Pawn && (RankOf(to) == 0 || RankOf(to) == 7)) {
        const PieceType effective = promo == NoPieceType ? Queen : promo;
        placed = MakePiece(us, effective);
    }

    // --- Bitboards and evaluation caches ---------------------------------------
    squares_[from] = 0;
    type_bb_[kind] &= ~SquareBit(from);
    color_bb_[us] &= ~SquareBit(from);
    occupancy_ &= ~SquareBit(from);
    AddPieceEval(from, mover, -1);

    if (is_capture) {
        squares_[captured_square] = 0;
        const PieceType cap_kind = PieceKind(captured);
        type_bb_[cap_kind] &= ~SquareBit(captured_square);
        color_bb_[them] &= ~SquareBit(captured_square);
        occupancy_ &= ~SquareBit(captured_square);
        AddPieceEval(captured_square, captured, -1);
    }

    squares_[to] = placed;
    const PieceType placed_kind = PieceKind(placed);
    type_bb_[placed_kind] |= SquareBit(to);
    color_bb_[us] |= SquareBit(to);
    occupancy_ |= SquareBit(to);
    AddPieceEval(to, placed, 1);
    if (placed_kind == King) king_sq_[us] = to;

    // Castling hops the rook too. Rights are stripped below regardless.
    const int file_delta = FileOf(to) - FileOf(from);
    if (kind == King && (file_delta == 2 || file_delta == -2)) {
        const int home_rank = us == White ? 0 : 7;
        const Square rook_from = file_delta == 2 ? MakeSquare(7, home_rank)
                                                  : MakeSquare(0, home_rank);
        const Square rook_to = file_delta == 2 ? MakeSquare(5, home_rank)
                                               : MakeSquare(3, home_rank);
        const Piece rook = MakePiece(us, Rook);
        squares_[rook_from] = 0;
        squares_[rook_to] = rook;
        type_bb_[Rook] &= ~SquareBit(rook_from);
        type_bb_[Rook] |= SquareBit(rook_to);
        color_bb_[us] &= ~SquareBit(rook_from);
        color_bb_[us] |= SquareBit(rook_to);
        occupancy_ &= ~SquareBit(rook_from);
        occupancy_ |= SquareBit(rook_to);
        AddPieceEval(rook_from, rook, -1);
        AddPieceEval(rook_to, rook, 1);
        // The rook changed square, so its Zobrist contribution must move too.
        key_ ^= KeyPiece(rook, rook_from);
        key_ ^= KeyPiece(rook, rook_to);
    }

    // --- Castling rights --------------------------------------------------------
    const std::uint32_t old_castling = castling_;
    std::uint32_t rights = castling_;
    if (kind == King) {
        rights &= us == White ? ~(kCastleK | kCastleQ) : ~(kCastlek | kCastleq);
    }
    if (from == MakeSquare(7, 0) || to == MakeSquare(7, 0)) rights &= ~kCastleK;
    if (from == MakeSquare(7, 7) || to == MakeSquare(7, 7)) rights &= ~kCastlek;
    if (from == MakeSquare(0, 0) || to == MakeSquare(0, 0)) rights &= ~kCastleQ;
    if (from == MakeSquare(0, 7) || to == MakeSquare(0, 7)) rights &= ~kCastleq;
    UpdateCastlingHash(old_castling, rights);
    castling_ = rights;

    // --- En passant target ---------------------------------------------------------
    const Square old_ep = ep_square_;
    Square new_ep = NoSquare;
    if (kind == Pawn && !is_capture) {
        // Ranks are zero-based: a white double push runs from rank index 1 to
        // index 3 with the ep target one square above the landing square;
        // black mirrors from index 6 down to index 4.
        if (us == White && RankOf(from) == 1 && RankOf(to) == 3) new_ep = static_cast<Square>(from + 8);
        if (us == Black && RankOf(from) == 6 && RankOf(to) == 4) new_ep = static_cast<Square>(from - 8);
    }
    UpdateEpKey(old_ep, new_ep);
    ep_square_ = new_ep;

    // --- Clocks and side -----------------------------------------------------------
    halfmove_clock_ = (kind == Pawn || is_capture) ? 0u : halfmove_clock_ + 1u;
    if (us == Black) ++fullmove_number_;
    side_ ^= 1u;

    // --- Zobrist key -----------------------------------------------------------------
    key_ ^= KeyPiece(mover, from);
    if (is_capture) key_ ^= KeyPiece(captured, captured_square);
    key_ ^= KeyPiece(placed, to);
    key_ ^= kZobrist.side;

    return true;
}

void Position::UnmakeMove(const Frame& frame) {
    const Move move = frame.move;
    const Square from = MoveFrom(move);
    const Square to = MoveTo(move);
    const Color mover = Opposite(static_cast<Color>(side_));
    const Color them = Opposite(mover);
    (void)them;

    // Reconstruct the moved piece: a promotion reverts to its pawn.
    Piece mover_piece;
    if (MovePromotion(move) != NoPieceType) {
        mover_piece = MakePiece(mover, Pawn);
    } else {
        mover_piece = squares_[to];
    }

    squares_[to] = 0;
    if (frame.captured_piece != 0) {
        squares_[frame.captured_square] = frame.captured_piece;
    }
    squares_[from] = mover_piece;

    // Undo the rook hop for castling moves.
    const int file_delta = FileOf(to) - FileOf(from);
    if (PieceKind(mover_piece) == King && (file_delta == 2 || file_delta == -2)) {
        const int home_rank = mover == White ? 0 : 7;
        const Square rook_from = file_delta == 2 ? MakeSquare(7, home_rank)
                                                  : MakeSquare(0, home_rank);
        const Square rook_to = file_delta == 2 ? MakeSquare(5, home_rank)
                                               : MakeSquare(3, home_rank);
        squares_[rook_from] = MakePiece(mover, Rook);
        squares_[rook_to] = 0;
    }

    // Everything else is restored wholesale from the record.
    for (int i = 0; i < 7; ++i) type_bb_[i] = frame.type_bb[i];
    color_bb_[White] = frame.color_bb[0];
    color_bb_[Black] = frame.color_bb[1];
    occupancy_ = frame.occupancy;
    castling_ = frame.castling;
    halfmove_clock_ = frame.halfmove_clock;
    fullmove_number_ = frame.fullmove_number;
    ep_square_ = frame.ep_square;
    material_ = frame.material;
    phase_ = frame.phase;
    mg_score_ = frame.mg_score;
    eg_score_ = frame.eg_score;
    key_ = frame.key;
    side_ ^= 1u;
    if (PieceKind(mover_piece) == King) king_sq_[mover] = from;
}

namespace {

// --- Generation helpers ---------------------------------------------------------

constexpr PieceType kPromoTypes[4] = {Queen, Rook, Bishop, Knight};

// Emits the four promotion variants of (from, to); returns the new count.
int EmitPromotions(Square from, Square to, Move* out, int count, int capacity) {
    for (int i = 0; i < 4 && count < capacity; ++i) {
        out[count++] = MakeMove(from, to, kPromoTypes[i]);
    }
    return count;
}

// Pseudo-legal moves for the side to move: every geometrically possible move,
// ignoring king safety. `captures_only` restricts to captures and en passant.
// This is the single home of all move geometry; the legal
// layer filters its output through scratch make/unmake.
int GeneratePseudoLegal(const Position& pos, Move* out, int capacity, bool captures_only) {
    const Color us = pos.SideToMove();
    const Color them = Opposite(us);
    const std::uint64_t occupancy = pos.Occupancy();
    const std::uint64_t ours = pos.ByColor(us);
    const std::uint64_t theirs = pos.ByColor(them);
    int count = 0;

    // One pawn destination: quiet pushes only when allowed, promotions
    // expanded. Only pawns promote -- every other piece type goes through the
    // plain emitter below, or a rook reaching the back rank would sprout four
    // phantom promotion moves.
    auto emit_pawn = [&](Square from, Square to, bool capture) {
        if (captures_only && !capture) return;
        if (count >= capacity) return;
        if (us == White ? RankOf(to) == 7 : RankOf(to) == 0) {
            count = EmitPromotions(from, to, out, count, capacity);
        } else {
            out[count++] = MakeMove(from, to);
        }
    };
    // One non-pawn destination: a single quiet or capturing move. Only pawns
    // promote; a rook or queen reaching the back rank is an ordinary move.
    // (IsLegal already enforced this -- the generator now agrees, so the two
    // legality sources can never disagree about phantom promotions again.)
    auto emit = [&](Square from, Square to, bool capture) {
        if (captures_only && !capture) return;
        if (count >= capacity) return;
        out[count++] = MakeMove(from, to);
    };

    // --- Pawns --------------------------------------------------------------------
    std::uint64_t pawns = pos.Pieces(Pawn) & ours;
    while (pawns != 0 && count < capacity) {
        const Square from = bitboards::PopLsb(pawns);
        const int f = FileOf(from);
        const int r = RankOf(from);
        const int front = us == White ? 1 : -1;
        // Forward captures plus en passant. The ep target only counts when an
        // enemy pawn truly sits behind it (a FEN may claim an ep square with
        // no capturable pawn next to it).
        for (int df = -1; df <= 1; df += 2) {
            const int cf = f + df;
            const int cr = r + front;
            if (cf < 0 || cf > 7 || cr < 0 || cr > 7) continue;
            const Square to = MakeSquare(cf, cr);
            if ((occupancy & SquareBit(to)) != 0 && (theirs & SquareBit(to)) != 0) {
                emit_pawn(from, to, true);
            } else if (to == pos.EnPassant() && (occupancy & SquareBit(to)) == 0) {
                const Square behind = static_cast<Square>(us == White ? to - 8 : to + 8);
                if (pos.At(behind) == MakePiece(them, Pawn)) emit_pawn(from, to, true);
            }
        }
        if (captures_only) continue;
        // Single push, then the double push from the start rank.
        const Square one = MakeSquare(f, r + front);
        if ((occupancy & SquareBit(one)) == 0) {
            emit_pawn(from, one, false);
            const int start_rank = us == White ? 1 : 6;
            if (r == start_rank) {
                const Square two = MakeSquare(f, r + 2 * front);
                if ((occupancy & SquareBit(two)) == 0) emit_pawn(from, two, false);
            }
        }
    }

    // --- Knights, bishops, rooks, queens, kings -------------------------------------
    for (int t = Knight; t <= King && count < capacity; ++t) {
        const PieceType type = static_cast<PieceType>(t);
        std::uint64_t bb = pos.Pieces(type) & ours;
        while (bb != 0 && count < capacity) {
            const Square from = bitboards::PopLsb(bb);
            std::uint64_t targets = 0;
            switch (type) {
                case Knight: targets = bitboards::KnightAttacks(from); break;
                case Bishop: targets = bitboards::BishopAttacks(from, occupancy); break;
                case Rook:   targets = bitboards::RookAttacks(from, occupancy); break;
                case Queen:  targets = bitboards::QueenAttacks(from, occupancy); break;
                case King:   targets = bitboards::KingAttacks(from); break;
                default: break;
            }
            targets &= ~ours;
            while (targets != 0 && count < capacity) {
                const Square to = bitboards::PopLsb(targets);
                emit(from, to, (occupancy & SquareBit(to)) != 0);
            }
        }
    }

    // --- Castling ---------------------------------------------------------------------
    // Rights alone are not enough: the path must be clear and the king may not
    // cross or land on an attacked square. The landing square's safety is also
    // covered by the generic king-safety filter, but the intermediate square is
    // not, so it is checked here.
    if (!captures_only) {
        const std::uint32_t rights = pos.CastlingRights();
        if (rights != 0) {
            const Square king_sq = pos.KingSquare(us);
            const int back_rank = us == White ? 0 : 7;
            if (king_sq == MakeSquare(4, back_rank)) {
                const std::uint32_t side_bits =
                    us == White ? (kCastleK | kCastleQ) : (kCastlek | kCastleq);
                const std::uint64_t blockers = occupancy | SquareBit(king_sq);
                // FIDE 3.8.2: castling is forbidden while the king is in check,
                // even if the destination square would be safe.
                if ((rights & side_bits) != 0 && !pos.IsAttacked(king_sq, them)) {
                    // King side: f/g empty, e/f/g safe, rook home.
                    if (rights & (us == White ? kCastleK : kCastlek)) {
                        const Square rook_sq = MakeSquare(7, back_rank);
                        const Square f = MakeSquare(5, back_rank);
                        const Square g = MakeSquare(6, back_rank);
                        if (pos.At(rook_sq) == MakePiece(us, Rook) &&
                            (blockers & (SquareBit(f) | SquareBit(g))) == 0 &&
                            !pos.IsAttacked(f, them) && !pos.IsAttacked(g, them)) {
                            // Capacity guard like every other emitter: a caller
                            // span may be smaller than the full move count.
                            if (count < capacity) out[count++] = MakeMove(king_sq, g);
                        }
                    }
                    // Queen side: b/c/d empty, c/d safe (b1 may be occupied).
                    if (rights & (us == White ? kCastleQ : kCastleq)) {
                        const Square rook_sq = MakeSquare(0, back_rank);
                        const Square b = MakeSquare(1, back_rank);
                        const Square c = MakeSquare(2, back_rank);
                        const Square d = MakeSquare(3, back_rank);
                        if (pos.At(rook_sq) == MakePiece(us, Rook) &&
                            (blockers & (SquareBit(b) | SquareBit(c) | SquareBit(d))) == 0 &&
                            !pos.IsAttacked(c, them) && !pos.IsAttacked(d, them)) {
                            if (count < capacity) out[count++] = MakeMove(king_sq, c);
                        }
                    }
                }
            }
        }
    }
    return count;
}

}  // namespace

// Builds the attacker-side type bitboards expected by bitboards::IsAttacked.
void AttackerTypeBoards(const Position& pos, Color attacker, std::uint64_t* type_bb) {
    const std::uint64_t enemy = pos.ByColor(attacker);
    type_bb[0] = 0;
    for (int t = 1; t <= 6; ++t) {
        type_bb[t] = pos.Pieces(static_cast<PieceType>(t)) & enemy;
    }
}

// --- Move ordering ------------------------------------------------------------------

// MVV-LVA weights come straight from pst::kMaterial, the same table SEE uses,
// so ordering and exchange evaluation can never disagree about piece worth.

int Position::MoveOrderScore(const Position& pos, Move move) {
    const Square to = MoveTo(move);
    const Piece victim = pos.At(to);
    const Piece attacker = pos.At(MoveFrom(move));
    int score = 0;
    // Captures dominate: the more valuable the victim, the higher the score,
    // minus a bonus for the attacker's value so cheap captures with expensive
    // pieces win over expensive victims defended by cheap ones.
    if (ValidPiece(victim) && PieceColor(victim) != PieceColor(attacker)) {
        score = 10 * pst::kMaterial[PieceKind(victim)] - pst::kMaterial[PieceKind(attacker)];
    }
    // Promotions matter even when quiet: a queen for free beats everything.
    if (MovePromotion(move) != NoPieceType) {
        score += 10 * pst::kMaterial[MovePromotion(move)];
    }
    // Checks are worth probing early too, but detecting one costs a full
    // make/unmake -- more than early probing would save at this layer -- so
    // checks stay unscored deliberately.
    return score;
}

// --- Legality and terminal states ---------------------------------------------------

// True when (from, to) is geometrically producible by `mover`, ignoring king
// safety. This mirrors the geometry rules of GeneratePseudoLegal for exactly
// one candidate instead of generating every move and scanning: pawns check
// pushes/captures/double pushes/promotion lanes and en passant, leapers and
// sliders consult their attack tables against current occupancy, and kings
// additionally get castling (which needs rights, an unattacked king, clear
// path squares). Keeping the two in sync is the price of the speedup;
// tests/check_filter.cpp is the differential oracle that enforces it.
bool PseudoLegalSingle(const Position& pos, Square origin, Square dest, Piece mover) {
    const Color us = PieceColor(mover);
    const Color them = Opposite(us);
    const std::uint64_t occupancy = pos.Occupancy();
    const std::uint64_t ours = pos.ByColor(us);
    const PieceType type = PieceKind(mover);
    const bool target_occupied = (occupancy & SquareBit(dest)) != 0;

    switch (type) {
        case Pawn: {
            const int front = us == White ? 1 : -1;
            const int df = FileOf(dest) - FileOf(origin);
            const int dr = RankOf(dest) - RankOf(origin);
            const int adr = dr > 0 ? dr : -dr;
            // Single/double push: straight ahead, never over an occupied
            // square, and the double only from the start rank with both
            // squares empty. Promotions are plain pushes to the last rank.
            if (df == 0 && dr == front && !target_occupied) return true;
            if (df == 0 && dr == 2 * front && RankOf(origin) == (us == White ? 1 : 6) &&
                !target_occupied) {
                const Square mid = static_cast<Square>(origin + front * 8);
                return (occupancy & SquareBit(mid)) == 0;
            }
            // Forward captures and en passant: one diagonal step FORWARD onto
            // an enemy piece, or onto the ep target when an enemy pawn truly
            // sits behind it (a FEN may claim an ep square with nothing
            // capturable). The forward direction is mandatory -- a pawn never
            // captures backwards.
            if (dr == front && adr == 1 && (df == 1 || df == -1)) {
                if (target_occupied && pos.ByColor(them) & SquareBit(dest)) return true;
                if (dest == pos.EnPassant() && !target_occupied) {
                    const Square behind = static_cast<Square>(us == White ? dest - 8 : dest + 8);
                    return pos.At(behind) == MakePiece(them, Pawn);
                }
            }
            return false;
        }
        // (Pawn case ends above; promotion legality is enforced by the caller
        // because it depends on the requested promotion type.)
        case Knight:
            return (bitboards::KnightAttacks(origin) & SquareBit(dest)) != 0 &&
                   !(ours & SquareBit(dest));
        case Bishop:
            return (bitboards::BishopAttacks(origin, occupancy) & SquareBit(dest)) != 0 &&
                   !(ours & SquareBit(dest));
        case Rook:
            return (bitboards::RookAttacks(origin, occupancy) & SquareBit(dest)) != 0 &&
                   !(ours & SquareBit(dest));
        case Queen:
            return (bitboards::QueenAttacks(origin, occupancy) & SquareBit(dest)) != 0 &&
                   !(ours & SquareBit(dest));
        case King: {
            if ((bitboards::KingAttacks(origin) & SquareBit(dest)) != 0 &&
                !(ours & SquareBit(dest))) {
                return true;
            }
            // Castling: rights present, king and rook home, path clear, and
            // neither the king's square nor the transit/landing squares
            // attacked. Mirrors the castling block of GeneratePseudoLegal.
            const std::uint32_t rights = pos.CastlingRights();
            const Square king_sq = pos.KingSquare(us);
            if (king_sq != origin || rights == 0 || pos.IsAttacked(origin, them)) return false;
            const int back_rank = us == White ? 0 : 7;
            if (RankOf(origin) != back_rank) return false;
            const std::uint32_t side_bits =
                us == White ? (kCastleK | kCastleQ) : (kCastlek | kCastleq);
            if ((rights & side_bits) == 0) return false;
            const std::uint64_t blockers = occupancy | SquareBit(king_sq);
            // The destination must be the exact castling landing square:
            // g1/g8 for king side, c1/c8 for queen side. Matching on file
            // alone would let any king move toward that file validate.
            if (dest == MakeSquare(6, back_rank)) {  // King side: f/g empty, safe, rook home.
                if ((rights & (us == White ? kCastleK : kCastlek)) == 0) return false;
                const Square rook_sq = MakeSquare(7, back_rank);
                const Square f = MakeSquare(5, back_rank);
                const Square g = MakeSquare(6, back_rank);
                return pos.At(rook_sq) == MakePiece(us, Rook) &&
                       (blockers & (SquareBit(f) | SquareBit(g))) == 0 &&
                       !pos.IsAttacked(f, them) && !pos.IsAttacked(g, them);
            }
            if (dest == MakeSquare(2, back_rank)) {  // Queen side: b/c/d empty, c/d safe, rook home.
                if ((rights & (us == White ? kCastleQ : kCastleq)) == 0) return false;
                const Square rook_sq = MakeSquare(0, back_rank);
                const Square b = MakeSquare(1, back_rank);
                const Square c = MakeSquare(2, back_rank);
                const Square d = MakeSquare(3, back_rank);
                return pos.At(rook_sq) == MakePiece(us, Rook) &&
                       (blockers & (SquareBit(b) | SquareBit(c) | SquareBit(d))) == 0 &&
                       !pos.IsAttacked(c, them) && !pos.IsAttacked(d, them);
            }
            return false;
        }
        default:
            return false;
    }
}

bool Position::IsLegal(Move move) const {
    // Cheap rejects first: an empty or enemy origin square can never be legal.
    const Square from = MoveFrom(move);
    const Square to = MoveTo(move);
    const Piece mover = At(from);
    if (!ValidPiece(mover) || PieceColor(mover) != SideToMove()) return false;
    // Promotion discipline: only a pawn arriving on the far rank may carry a
    // promotion type, and every other move must carry none. Without this, a
    // packed move with stray promotion bits would validate as its quiet shape.
    const PieceType promo = MovePromotion(move);
    const bool last_rank = (SideToMove() == White && RankOf(to) == 7) ||
                           (SideToMove() == Black && RankOf(to) == 0);
    if (PieceKind(mover) == Pawn) {
        if (promo != NoPieceType && !last_rank) return false;
    } else if (promo != NoPieceType) {
        return false;
    }
    // Geometry check without generating anything: one attack-table lookup per
    // candidate instead of a full pseudo-legal sweep plus linear scan.
    if (!PseudoLegalSingle(*this, from, to, mover)) return false;
    // A move is illegal if it leaves the mover's own king attacked. Capture
    // the mover's color before MakeMove flips the side flag, then test that
    // king on the resulting position.
    const Color us = SideToMove();
    Position scratch = *this;
    Frame frame;
    if (!scratch.MakeMove(move, frame, false)) return false;
    return !scratch.IsInCheck(us);
}

// Legal-move filter shared by GenerateLegalMoves and GenerateCaptures.
//
// In check, only moves that address the check can be legal: capture the
// checking piece, interpose on a slider's ray, or move the king. Everything
// else is skipped without a scratch make/unmake at all -- in checked
// positions that turns dozens of candidates into a handful of attack queries,
// which is what keeps mate/stalemate detection and quiescence cheap.
//
// The pre-filter is deliberately conservative: it may only ever skip moves
// that cannot possibly be legal. Correctness is still decided by the
// post-make attack query, so even an exotic case (an en passant capture that
// happens to remove the checker) stays legal -- such moves are whitelisted
// explicitly below and then verified normally.
int FilterLegal(const Position& pos, const Move* pseudo, int n, Move* out, int capacity) {
    const Color us = pos.SideToMove();
    const Color them = Opposite(us);
    const Square ks = pos.KingSquare(us);
    Position scratch = pos;
    Position::Frame frame;
    int count = 0;

    if (!pos.IsInCheck(us)) {
        for (int i = 0; i < n && count < capacity; ++i) {
            if (!scratch.MakeMove(pseudo[i], frame, false)) continue;
            if (!scratch.IsInCheck(us)) out[count++] = pseudo[i];
            scratch.UnmakeMove(frame);
        }
        return count;
    }

    // --- Identify the checkers and the interposition squares ------------------
    const std::uint64_t occ = pos.Occupancy();
    const std::uint64_t theirs = pos.ByColor(them);
    std::uint64_t checkers = 0;    // Enemy pieces currently attacking ks.
    std::uint64_t blocks = 0;      // Squares where an interposing piece could land.

    // Diagonal adjacency is symmetric: the enemy pawns attacking ks sit
    // exactly on the squares a friendly pawn would attack from ks.
    auto note_linear = [&](std::uint64_t hits, bool diagonal) {
        std::uint64_t bb = hits;
        while (bb != 0) {
            const Square c = static_cast<Square>(bitboards::PopLsb(bb));
            checkers |= SquareBit(c);
            // Ray from the king stopped at the checker: every square on it
            // (the checker included, harmlessly) is a potential block square.
            const std::uint64_t ray = diagonal
                ? bitboards::BishopAttacks(ks, SquareBit(c))
                : bitboards::RookAttacks(ks, SquareBit(c));
            blocks |= ray & ~SquareBit(ks);
        }
    };
    note_linear(bitboards::PawnAttacks(ks, us) & pos.Pieces(Pawn) & theirs, false);
    note_linear(bitboards::KnightAttacks(ks) & pos.Pieces(Knight) & theirs, false);
    note_linear(bitboards::KingAttacks(ks) & pos.Pieces(King) & theirs, false);
    note_linear(bitboards::RookAttacks(ks, occ) &
                    ((pos.Pieces(Rook) | pos.Pieces(Queen)) & theirs), false);
    note_linear(bitboards::BishopAttacks(ks, occ) &
                    ((pos.Pieces(Bishop) | pos.Pieces(Queen)) & theirs), true);

    // An en passant capture removes a pawn that is *not* on the destination
    // square, so it can never be whitelisted by checkers/blocks alone; allow
    // every ep attempt while in check and let the query below judge it.
    const Square ep = pos.EnPassant();

    for (int i = 0; i < n && count < capacity; ++i) {
        const Move m = pseudo[i];
        const Square from = MoveFrom(m);
        const Square to = MoveTo(m);
        const bool king_move = from == ks;  // Also covers castling attempts.
        const bool on_response = (checkers | blocks) & SquareBit(to);
        const bool ep_attempt = ep != NoSquare && to == ep &&
                                PieceKind(pos.At(from)) == Pawn;
        if (!king_move && !on_response && !ep_attempt) continue;
        if (!scratch.MakeMove(m, frame, false)) continue;
        if (!scratch.IsInCheck(us)) out[count++] = m;
        scratch.UnmakeMove(frame);
    }
    return count;
}

int Position::GenerateLegalMoves(Move* out, int capacity) const {
    Move pseudo[512];
    const int n = GeneratePseudoLegal(*this, pseudo, 512, false);
    return FilterLegal(*this, pseudo, n, out, capacity);
}

int Position::GenerateCaptures(Move* out, int capacity) const {
    Move pseudo[512];
    const int n = GeneratePseudoLegal(*this, pseudo, 512, true);
    return FilterLegal(*this, pseudo, n, out, capacity);
}

int Position::GenerateLegalMoves(std::span<Move> out) const {
    return GenerateLegalMoves(out.data(), static_cast<int>(out.size()));
}

int Position::GenerateCaptures(std::span<Move> out) const {
    return GenerateCaptures(out.data(), static_cast<int>(out.size()));
}

int Position::CountLegalMoves() const {
    Move buffer[512];
    return GenerateLegalMoves(buffer, 512);
}

bool Position::HasLegalMove() const {
    Move pseudo[512];
    const int n = GeneratePseudoLegal(*this, pseudo, 512, false);
    const Color us = SideToMove();
    Position scratch = *this;
    Frame frame;
    for (int i = 0; i < n; ++i) {
        if (!scratch.MakeMove(pseudo[i], frame, false)) continue;
        const bool safe = !scratch.IsInCheck(us);
        scratch.UnmakeMove(frame);
        if (safe) return true;
    }
    return false;
}

bool Position::IsInCheck() const { return IsInCheck(SideToMove()); }

bool Position::IsInCheck(Color color) const {
    const Square king_sq = king_sq_[color];
    if (king_sq == NoSquare) return false;
    const Color attacker = Opposite(color);
    std::uint64_t type_bb[7];
    AttackerTypeBoards(*this, attacker, type_bb);
    return bitboards::IsAttacked(king_sq, attacker, type_bb, occupancy_);
}

bool Position::IsInsufficientMaterial() const {
    // Any pawn, rook or queen guarantees sufficient material.
    if ((occupancy_ & (type_bb_[Pawn] | type_bb_[Rook] | type_bb_[Queen])) != 0) {
        return false;
    }
    const std::uint64_t minors = type_bb_[Knight] | type_bb_[Bishop];
    const int minor_count = bitboards::PopCount(minors);
    if (minor_count <= 1) return true;  // K vs K, K+minor vs K.
    if (minor_count == 2 && type_bb_[Knight] == 0) {
        // Both sides have exactly one bishop; same-colored squares => dead.
        std::uint64_t white_bishops = type_bb_[Bishop] & color_bb_[White];
        std::uint64_t black_bishops = type_bb_[Bishop] & color_bb_[Black];
        if (bitboards::PopCount(white_bishops) == 1 && bitboards::PopCount(black_bishops) == 1) {
            // Same-colour bishops draw when their square colours match; the
            // unsigned arithmetic keeps the bitwise operands checker-clean.
            const unsigned w = static_cast<unsigned>(bitboards::LsbSquare(white_bishops));
            const unsigned b = static_cast<unsigned>(bitboards::LsbSquare(black_bishops));
            return ((w >> 3u) + (w & 7u)) % 2u == ((b >> 3u) + (b & 7u)) % 2u;
        }
    }
    return false;
}

bool Position::IsAttacked(Square sq, Color by) const {
    std::uint64_t type_bb[7];
    AttackerTypeBoards(*this, by, type_bb);
    return bitboards::IsAttacked(sq, by, type_bb, occupancy_);
}

namespace {

// --- Static exchange evaluation ---------------------------------------------------

// SEE piece values are pst::kMaterial (identical centipawn values); reusing
// that table keeps a single source of truth for piece worth.

// Every piece of `side` that geometrically attacks `target`, weakest first.
// Sliders are evaluated with x-ray occupancy: pieces captured earlier in the
// exchange are already off `occ`, so blocked rays open up exactly as in a real
// sequence. The king is deliberately NOT an attacker: recapturing with a king
// is near-always bad and "capturing" an enemy king is illegal, so modelling
// it would fabricate impossible swings. The bias never overestimates.
int GatherSeeAttackers(const Position& pos, Square target, std::uint64_t occ,
                       Color side, Square* out) {
    const std::uint64_t side_bb = pos.ByColor(side);
    const int tf = FileOf(target);
    const int tr = RankOf(target);
    int n = 0;

    // Reverse-pawn geometry mirrors LeaperTables in bitboard.cpp: a white
    // pawn attacks `target` from target-9 / target-7, a black pawn from
    // target+7 / target+9, with file guards against rank wrap.
    std::uint64_t pawn_mask = 0;
    if (side == White) {
        if (tr >= 1 && tf > 0) pawn_mask |= SquareBit(static_cast<Square>(target - 9));
        if (tr >= 1 && tf < 7) pawn_mask |= SquareBit(static_cast<Square>(target - 7));
    } else {
        if (tr < 7 && tf > 0) pawn_mask |= SquareBit(static_cast<Square>(target + 7));
        if (tr < 7 && tf < 7) pawn_mask |= SquareBit(static_cast<Square>(target + 9));
    }
    std::uint64_t bb = pawn_mask & pos.Pieces(Pawn) & side_bb;
    while (bb != 0) out[n++] = bitboards::PopLsb(bb);

    bb = bitboards::KnightAttacks(target) & pos.Pieces(Knight) & side_bb;
    while (bb != 0) out[n++] = bitboards::PopLsb(bb);

    bb = bitboards::BishopAttacks(target, occ) & pos.Pieces(Bishop) & side_bb;
    while (bb != 0) out[n++] = bitboards::PopLsb(bb);

    bb = bitboards::RookAttacks(target, occ) & pos.Pieces(Rook) & side_bb;
    while (bb != 0) out[n++] = bitboards::PopLsb(bb);

    bb = bitboards::QueenAttacks(target, occ) & pos.Pieces(Queen) & side_bb;
    while (bb != 0) out[n++] = bitboards::PopLsb(bb);

    // Insertion sort by piece value, weakest first. n <= ~15 in practice.
    for (int i = 1; i < n; ++i) {
        const Square key_sq = out[i];
        const int key_val = pst::kMaterial[PieceKind(pos.At(key_sq))];
        int j = i - 1;
        while (j >= 0 && pst::kMaterial[PieceKind(pos.At(out[j]))] > key_val) {
            out[j + 1] = out[j];
            --j;
        }
        out[j + 1] = key_sq;
    }
    return n;
}

// Recursive SEE core. `sitting` is the value of the piece occupying
// `target`; `side` to move either captures it with its weakest attacker --
// banking `sitting` and handing the reply to the opponent -- or declines,
// which ends the chain worth zero. The floor at zero IS the decline option:
// a side never accepts a continuation that loses material when stopping is
// available, and it also keeps the recursion finite (no infinite recapture
// ladders). Consequence for callers: the result is the *realized* value of
// choosing the capture, clamped at zero -- a sequence that loses material
// reads as 0 (it would simply be declined), never as a negative number.
// `sitting_value`/`depth_left` are named apart from each other on purpose:
// both are plain ints and adjacent, so identical names would let a swap slip
// through review and the checker alike.
int SeeChain(const Position& pos, Square target, std::uint64_t occ, Color side,
             int sitting_value, int depth_left) {
    if (depth_left >= 16) return 0;  // Runaway guard; unreachable in real positions.
    Square attackers[16];
    const int n = GatherSeeAttackers(pos, target, occ, side, attackers);
    if (n == 0) return 0;
    const Square attacker = attackers[0];  // Weakest first.
    const int attacker_value = pst::kMaterial[PieceKind(pos.At(attacker))];
    // The attacker replaces whatever sat on `target`: the captured piece is
    // removed from the board and the attacker takes its place. Without this
    // step the next ply would re-collect the same prize and the chain would
    // oscillate until the depth cap. Raw Clear/Put are safe here -- SEE only
    // reads geometry, never the evaluation caches -- and `occ` mirrors the
    // swap so x-ray rays stay open through the exchange.
    Position next = pos;
    next.Clear(target);
    next.Clear(attacker);
    next.Put(target, pos.At(attacker));  // Attacker keeps its own color bit.
    const int response = SeeChain(next, target, next.Occupancy(), Opposite(side),
                                  attacker_value, depth_left + 1);
    const int gain = sitting_value - response;
    return gain > 0 ? gain : 0;
}

}  // namespace

int Position::See(Move move) const {
    const Square from = MoveFrom(move);
    const Square to = MoveTo(move);
    const Color us = SideToMove();
    const Piece mover = At(from);
    if (!ValidPiece(mover)) return 0;

    // Value banked by the initial capture (normal capture or en passant).
    int sitting = 0;
    std::uint64_t occ = occupancy_;
    if (At(to) != 0) {
        sitting = pst::kMaterial[PieceKind(At(to))];
        occ &= ~SquareBit(to);
    } else if (PieceKind(mover) == Pawn && to == ep_square_) {
        sitting = pst::kMaterial[Pawn];
        const Square behind = static_cast<Square>(us == White ? to - 8 : to + 8);
        occ &= ~SquareBit(behind);
    }
    occ &= ~SquareBit(from);

    // The mover lands on `to` wearing its promotion piece, if any.
    PieceType placed_kind = PieceKind(mover);
    if (PieceKind(mover) == Pawn && (RankOf(to) == 0 || RankOf(to) == 7)) {
        const PieceType promo = MovePromotion(move);
        if (promo != NoPieceType) placed_kind = promo;
    }
    const int placed_value = pst::kMaterial[placed_kind];
    occ |= SquareBit(to);

    // Materialize the post-capture board: the captured piece (or the hidden
    // e.p. pawn) leaves, and the mover -- wearing its promotion piece, if any
    // -- lands on `to`. SeeChain then evaluates the replies on this position.
    Position after = *this;
    if (At(to) != 0) after.Clear(to);
    else if (PieceKind(mover) == Pawn && to == ep_square_) {
        after.Clear(static_cast<Square>(us == White ? to - 8 : to + 8));
    }
    after.Clear(from);
    after.Put(to, PieceKind(mover) == Pawn && MovePromotion(move) != NoPieceType
                    ? static_cast<Piece>(static_cast<unsigned>(MovePromotion(move)) |
                                         (static_cast<unsigned>(mover) & 8u))
                    : At(from));

    // The mover banks the captured piece and lets SeeChain decide whether
    // the exchange continues profitably; the whole sequence is floored at
    // zero because declining a losing capture is always available.
    const int response = SeeChain(after, to, occ, Opposite(us), placed_value, 0);
    const int net = sitting - response;
    return net > 0 ? net : 0;
}

}  // namespace chessboard
