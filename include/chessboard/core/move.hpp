// Move representation shared by every chessboard-cpp component. A move packs
// origin square, destination square and promotion into 16 bits so transposition
// table slots and move-ordering buffers stay tiny. Zero means "no move".
#pragma once

#include <cstdint>

#include "chessboard/core/types.hpp"

namespace chessboard {

using Move = std::uint16_t;   // Packed move; 0 means "no move".

// Bit layout (little parts first):
//   bits  0..5  origin square        (0..63)
//   bits  6..11 destination square   (0..63)
//   bits 12..14 promotion piece type (Pawn..King; NoPieceType = quiet move)
constexpr int kFromShift = 0;
constexpr int kToShift = 6;
constexpr int kPromoShift = 12;

// All shifts/masks use unsigned operands: Move is uint16_t-backed but the
// shift-count literals are int, and the bitwise ops must stay unsigned.
constexpr Move MakeMove(Square from, Square to, PieceType promo = NoPieceType) {
    return static_cast<Move>((static_cast<unsigned>(from) << static_cast<unsigned>(kFromShift)) |
                             (static_cast<unsigned>(to) << static_cast<unsigned>(kToShift)) |
                             (static_cast<unsigned>(promo) << static_cast<unsigned>(kPromoShift)));
}

constexpr Square MoveFrom(Move move) {
    return static_cast<Square>((static_cast<unsigned>(move) >> static_cast<unsigned>(kFromShift)) & 0x3Fu);
}

constexpr Square MoveTo(Move move) {
    return static_cast<Square>((static_cast<unsigned>(move) >> static_cast<unsigned>(kToShift)) & 0x3Fu);
}

constexpr PieceType MovePromotion(Move move) {
    return static_cast<PieceType>((static_cast<unsigned>(move) >> static_cast<unsigned>(kPromoShift)) & 7u);
}

// True when two packed moves describe exactly the same board action.
constexpr bool SameMove(Move a, Move b) { return a == b; }

} // namespace chessboard