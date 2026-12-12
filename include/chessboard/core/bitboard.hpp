// Bitboard primitives: popcount, lsb extraction, precomputed attack sets for
// leapers/pawns, and occupancy-indexed sliding attacks (PDEP/PEXT tables).
//
// Memory discipline: every table here is a fixed-size static array in .rodata
// (~215 KB total). Slider entries are stored PEXT-compressed into uint16_t;
// nothing is heap-allocated and nothing grows at runtime.
#pragma once

#include "chessboard/core/types.hpp"

namespace chessboard::bitboards {

// --- Popcount / index helpers ------------------------------------------------
int PopCount(std::uint64_t bb);

Square LsbSquare(std::uint64_t bb);

// Extract and clear the least-significant set bit.
Square PopLsb(std::uint64_t& bb);

// --- Rank / file masks -------------------------------------------------------
std::uint64_t RankMask(int rank);

std::uint64_t FileMask(int file);

// --- Attack sets for pieces whose targets do not depend on occupancy -------
std::uint64_t PawnAttacks(Square sq, Color color);

std::uint64_t KnightAttacks(Square sq);

std::uint64_t KingAttacks(Square sq);

// --- Sliding attacks (occupancy indexed) --------------------------------------
// Bishop/rook attacks use PDEP/PEXT-indexed, compressed lookup tables; queen
// is the union. The index PEXT(occupancy, relevant) is collision-free by
// construction, so no magic constants or searches are involved anywhere.
std::uint64_t BishopAttacks(Square sq, std::uint64_t blockers);

std::uint64_t RookAttacks(Square sq, std::uint64_t blockers);

std::uint64_t QueenAttacks(Square sq, std::uint64_t blockers);

// --- Attack queries ------------------------------------------------------------
// True if `sq` is attacked by a piece of `attacker`'s army. Piece-class aware:
// rays are only credited to rook/bishop/queen bitboards, so an enemy pawn
// sitting on a ray is never mistaken for a slider threat.
//   type_bb[1..6]: attacker's own bitboards, indexed by PieceType
//   occupied:      all occupied squares (blocks rays)
bool IsAttacked(Square sq, Color attacker, const std::uint64_t* type_bb,
                std::uint64_t occupied);

} // namespace chessboard::bitboards