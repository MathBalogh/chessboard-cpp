// Position: the authoritative board state and its make/unmake engine. A flat
// struct of bitboards plus a piece array (192 bytes measured) that is safe to copy by
// value; all caches (Zobrist key, material, phase, tapered eval) update
// incrementally so evaluation is O(1) and no allocation ever happens on the
// hot path.
#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>

#include "chessboard/core/bitboard.hpp"
#include "chessboard/core/move.hpp"
#include "chessboard/core/types.hpp"

namespace chessboard {

// Result codes for the parsing / move-application entry points.
enum class MoveResult : std::uint8_t {
    Success = 0,
    NotLegal,           // Move is not legal from this position.
    NoPieceOnFrom,      // Origin square holds nothing (or nothing of ours).
    InvalidPromotion,   // Promotion piece missing or attached to a non-pawn move.
    BadFen,             // FEN string could not be parsed.
};

const char* MoveResultName(MoveResult result);

class Position {
public:
    // --- Construction -------------------------------------------------------
    // Copy/move are implicit and cheap (a flat 192-byte struct, trivially
    // copyable -- see the static_asserts at the bottom of this header). A
    // copied Position carries every cache: key, material, eval sums. There is
    // deliberately no custom destructor or assignment; frames are POD stacks.
    Position() = default;              // Empty board, White to move.
    static Position StartPosition();   // Standard initial array.

    // Parses a standard FEN ("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1").
    // Strictly validated: exactly one king per side, consistent occupancy.
    static bool FromFen(std::string_view fen, Position& out);
    std::string ToFen() const;

    // --- Piece access ---------------------------------------------------------
    constexpr Piece At(Square sq) const { return squares_[sq]; }
    void Put(Square sq, Piece piece);    // Raw edit; call RecomputeCaches() after.
    void Clear(Square sq);               // Raw edit; call RecomputeCaches() after.

    // Full bitboards. `Pieces` is indexed 1..6 by PieceType; `ByColor` by Color.
    constexpr std::uint64_t Pieces(PieceType type) const { return type_bb_[type]; }
    constexpr std::uint64_t ByColor(Color color) const { return color_bb_[color]; }
    constexpr std::uint64_t Occupancy() const { return occupancy_; }
    constexpr Square KingSquare(Color color) const { return king_sq_[color]; }
    // Both spellings are equivalent; Side() returns the enum, SideToMove()
    // reads better at call sites that care about the mover rather than the bit.
    constexpr Color Side() const { return side_ == 0 ? White : Black; }
    constexpr Color SideToMove() const { return Side(); }
    // Updates the Zobrist key as well: callers must not have to remember.
    void SetSideToMove(Color color);

    constexpr std::uint32_t HalfmoveClock() const { return halfmove_clock_; }
    constexpr std::uint32_t FullmoveNumber() const { return fullmove_number_; }

    // Castling rights as a 4-bit mask: bit0 K, bit1 Q, bit2 k, bit3 q. The
    // individual bits are the kCastle* constants below, so callers can test or
    // clear a single right without hardcoding magic numbers:
    //   if (pos.CastlingRights() & Position::kCastleK) ...
    static constexpr std::uint32_t kCastleK = 1u << 0u;  // White kingside.
    static constexpr std::uint32_t kCastleQ = 1u << 1u;  // White queenside.
    static constexpr std::uint32_t kCastlek = 1u << 2u;  // Black kingside.
    static constexpr std::uint32_t kCastleq = 1u << 3u;  // Black queenside.
    // Union of every defined right (bits outside this mask are rejected by
    // SetCastlingRights and the FEN parser).
    static constexpr std::uint32_t AnyRights = kCastleK | kCastleQ | kCastlek | kCastleq;

    constexpr std::uint32_t CastlingRights() const { return castling_; }
    void SetCastlingRights(std::uint32_t rights);

    // En passant target square, or NoSquare when none is set. Meaningful only
    // together with a pawn that can actually capture onto it.
    constexpr Square EnPassant() const { return ep_square_; }
    void SetEnPassant(Square sq);

    // --- Hashing ----------------------------------------------------------------
    // Incremental Zobrist key (pieces + side + castling + ep file).
    std::uint64_t Key() const { return key_; }
    // Recomputes the key from scratch; used to verify incrementality.
    std::uint64_t ComputeKey() const;

    // --- Repetition -------------------------------------------------------------
    // Positions repeat only when the same side is to move, so a draw claim is
    // made by comparing Zobrist keys, not boards. This library deliberately
    // keeps NO key history inside Position: copies stay cheap and the struct
    // stays trivially copyable. Instead the caller owns a small ring of keys
    // across make/unmake -- see RepetitionRing below -- which also makes the
    // semantics explicit for search code that only wants repetitions on the
    // current game path.
    //
    // Caller-owned fixed ring of past Zobrist keys, sized for the deepest
    // search the caller runs. POD and trivially copyable like Frame; pushing a
    // key evicts the oldest entry once full. Not part of Position, so copying
    // a Position never drags history along.
    struct RepetitionRing {
        static constexpr int kMaxSlots = 2048;  // Covers search plus the 50-move horizon.
        std::uint64_t slots[kMaxSlots]{};
        int count = 0;                          // Slots filled so far (capped).
        int head = 0;                           // Next write position.

        void Push(std::uint64_t key) {
            slots[head] = key;
            head = (head + 1) % kMaxSlots;
            if (count < kMaxSlots) ++count;
        }
    };

    // True when `key` has been seen at least `times` times in `ring`. Keys are
    // compared exactly (64-bit Zobrist), which is the standard practical
    // approximation of true position equality.
    static bool IsRepetition(std::uint64_t key, const RepetitionRing& ring,
                             int times = 2);
    // The number of occurrences of `key` in `ring` (0..ring capacity).
    static int CountKey(std::uint64_t key, const RepetitionRing& ring);

    // One make/unmake undo record. Kept POD so stacks of frames are cheap.
    // Declared before the movement API because MakeMove/UnmakeMove take one.
    struct Frame {
        Move move = 0;                  // The move that produced this frame.
        std::uint64_t key = 0;
        std::uint64_t type_bb[7]{};        // Piece-type bitboards before the move.
        std::uint64_t color_bb[2]{};       // Color bitboards before the move.
        std::uint64_t occupancy = 0;
        std::uint32_t castling = 0;
        std::uint32_t halfmove_clock = 0;
        std::uint32_t fullmove_number = 1;
        Square ep_square = NoSquare;
        Square captured_square = NoSquare; // Square the captured piece left (differs for ep).
        int material = 0;
        int phase = 0;
        // Separate mg/eg scores, not the blend: unmake must restore the exact
        // inputs the taper formula reads, and the blend is not invertible.
        int mg_score = 0;
        int eg_score = 0;
        Piece captured_piece = 0;
    };

    // --- Movement ------------------------------------------------------------------
    // True if `move` is legal from this position (king safety included).
    bool IsLegal(Move move) const;
    // Generates every legal move into `out` (up to `capacity`) and returns the
    // count. Each pseudo-legal candidate is filtered through a scratch
    // make/unmake against king safety, so the public position is never touched.
    int GenerateLegalMoves(Move* out, int capacity) const;
    // Same generation into a caller-owned span: `out.size()` is the capacity,
    // the return value is the count, and `out.first(count)` is the result.
    int GenerateLegalMoves(std::span<Move> out) const;
    // Capture-and-en-passant-only subset of GenerateLegalMoves.
    int GenerateCaptures(Move* out, int capacity) const;
    int GenerateCaptures(std::span<Move> out) const;
    int CountLegalMoves() const;

    // Heuristic ordering weight for `move` in this position: MVV-LVA centipawn
    // score for captures (victim value x10 minus attacker value), plus a bonus
    // for promotions. Quiet non-promotion moves score 0. Sort descending to
    // probe captures first -- the classic move-ordering starter kit; see
    // https://www.chessprogramming.org/Move_Ordering. Checks are deliberately
    // unscored: detecting them costs a make/unmake, more than early probing
    // would save at this layer.
    static int MoveOrderScore(const Position& pos, Move move);

    // Applies a move, recording everything needed to undo it into `frame`.
    // With `verify` true the move's legality is checked first; with false the
    // caller guarantees it (hot path). Returns false on malformed input
    // (no piece on the origin square, wrong side, failed verification).
    //
    // Unmake takes the frame, not the move: a Move alone cannot describe what
    // was captured, and re-deriving it would cost a scan. Callers on the hot
    // path keep a preallocated stack of frames; Position itself stays flat.
    bool MakeMove(Move move, Frame& frame, bool verify = false);
    // Reverts exactly one MakeMove call. `frame` must be the record that call
    // produced, and the position must still be in the state it left behind.
    void UnmakeMove(const Frame& frame);

    // True when the side to move has no legal move.
    bool HasLegalMove() const;
    // True when the side to move (or `color`) is attacked by an enemy piece.
    bool IsInCheck() const;
    bool IsInCheck(Color color) const;

    // Recognizes common dead positions (K vs K, K+N/B vs K, same-color bishops).
    bool IsInsufficientMaterial() const;

    // --- Evaluation baseline ---------------------------------------------------------
    // Material (white minus black, kings excluded), centipawns.
    int Material() const { return material_; }
    // Game phase 0..24 from non-pawn material (both sides combined).
    int Phase() const { return phase_; }
    // Tapered middlegame/endgame score from piece-square tables, white minus
    // black. Maintained incrementally as separate mg/eg sums; the taper blend
    // is applied here so the stored state stays exactly reversible.
    int TaperedScore() const {
        return (mg_score_ * (24 - phase_) + eg_score_ * phase_) / 24;
    }
    // Recomputes material/phase/tapered caches from the bitboards. Needed only
    // after building a position with raw Put()/Clear() edits.
    void RecomputeCaches();

    // Static exchange evaluation for a capture move: centipawns won by the
    // resulting exchange, counting recaptures in least-valuable-first order
    // with x-ray sliders (pins are not tracked). The king is never treated as
    // an attacker or recapturer, so a capture defended only by the king reads
    // optimistically -- fine for move ordering and quiescence pruning, but do
    // not treat the result as exact. Non-capture moves return 0.
    int See(Move move) const;

    // Attacked-square query used by move generation and SAN disambiguation.
    bool IsAttacked(Square sq, Color by) const;

    // --- Serialization -----------------------------------------------------------------
    // SAN for a legal move ("e4", "Nf3", "exd5", "O-O", "e8=Q+", "Qxd8#").
    std::string ToSan(Move move) const;
    // Plays a SAN move ("e4", "Nf3", "exd5", "O-O", "0-0-0", "e8=Q+", "Qxd8#!");
    // trailing "+", "#" and "!" markers are optional.
    MoveResult PlaySan(std::string_view san, Position& out) const;

private:
    void AddPieceEval(Square sq, Piece piece, int sign);
    void RemovePieceEval(Square sq, Piece piece, int sign);
    void UpdateCastlingHash(std::uint32_t old_rights, std::uint32_t new_rights);
    void UpdateEpKey(Square old_ep, Square new_ep);

    std::uint64_t type_bb_[7]{};      // Indexed by PieceType 1..6.
    std::uint64_t color_bb_[2]{};     // White, Black.
    std::uint64_t occupancy_ = 0;
    std::uint64_t key_ = 0;
    Piece squares_[64]{};
    Square king_sq_[2] = {NoSquare, NoSquare};
    std::uint32_t castling_ = 0;
    std::uint32_t halfmove_clock_ = 0;
    std::uint32_t fullmove_number_ = 1;
    Square ep_square_ = NoSquare;
    unsigned side_ = 0;               // 0 = White, 1 = Black.
    int material_ = 0;
    int phase_ = 0;
    int mg_score_ = 0;                // Middlegame PST sum, white minus black.
    int eg_score_ = 0;                // Endgame PST sum, white minus black.
};

// Layout invariants the whole design leans on. A silent change here would
// bloat every search stack (Frame) or break the "safe to copy by value"
// contract documented at the top of this header -- fail loudly at build time.
static_assert(sizeof(Position::Frame) == 136, "Frame layout changed; audit search-stack memory");
static_assert(std::is_trivially_copyable_v<Position>,
              "Position must stay trivially copyable (copy-by-value is part of the API)");
static_assert(std::is_trivially_copyable_v<Position::Frame>,
              "Frame must stay POD so move stacks are cheap");
static_assert(sizeof(Position) <= 192,
              "Position grew past its 192-byte budget; update README and re-audit");

} // namespace chessboard