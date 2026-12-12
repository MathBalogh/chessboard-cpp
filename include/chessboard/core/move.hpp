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

constexpr Move MakeMove(Square from, Square to, PieceType promo = NoPieceType) {
    return static_cast<Move>((static_cast<unsigned>(from) << kFromShift) |
                             (static_cast<unsigned>(to) << kToShift) |
                             (static_cast<unsigned>(promo) << kPromoShift));
}

constexpr Square MoveFrom(Move move) { return static_cast<Square>((move >> kFromShift) & 0x3F); }

constexpr Square MoveTo(Move move) { return static_cast<Square>((move >> kToShift) & 0x3F); }

constexpr PieceType MovePromotion(Move move) { return static_cast<PieceType>((move >> kPromoShift) & 0x7); }

// True when two packed moves describe exactly the same board action.
constexpr bool SameMove(Move a, Move b) { return a == b; }

} // namespace chessboard