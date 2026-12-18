// Shared internals for Position's translation units. Not a public header --
// nothing outside src/core includes this. Anything added here must earn its
// place: every extra TU boundary costs a little compile parallelism.
#pragma once

#include <cstdint>

#include "chessboard/core/board.hpp"

namespace chessboard {

// Castling-rights bits inside Position::castling_. Aliases of the public
// chessboard::Position::kCastle* constants (bit layout lives in board.hpp);
// static_asserts below keep them in sync if either ever drifts.
constexpr std::uint32_t kCastleK = Position::kCastleK;
constexpr std::uint32_t kCastleQ = Position::kCastleQ;
constexpr std::uint32_t kCastlek = Position::kCastlek;
constexpr std::uint32_t kCastleq = Position::kCastleq;
static_assert(kCastleK == 1u && kCastleQ == 2u && kCastlek == 4u && kCastleq == 8u,
              "Public castling bit layout changed; audit FEN and Zobrist code");

// Zobrist key material: piece/square, side, castling mask and ep-file keys.
// The constexpr constructor below generates them deterministically; the single
// definition of `kZobrist` lives in board.cpp.
struct ZobristKeys {
    std::uint64_t piece[16][64];   // [piece byte][square]
    std::uint64_t side;            // side to move (White = absent)
    std::uint64_t castling[16];    // rights mask
    std::uint64_t ep_file[8];      // en passant file (only when a capture exists)

    // Generated once from a fixed seed so every process agrees without
    // embedding a table. splitmix64 keeps the stream simple and unbiased
    // enough for hashing.
    constexpr ZobristKeys() : piece{{}}, side(0), castling{}, ep_file{} {
        std::uint64_t state = 0x243F6A8885A308D3ULL;
        auto next = [&state]() {
            state += 0x9E3779B97F4A7C15ULL;
            std::uint64_t z = state;
            // splitmix64 finalizer; unsigned shift counts keep the operands
            // unsigned for the bitwise-op checkers.
            z = (z ^ (z >> 30u)) * 0xBF58476D1CE4E5B9ULL;
            z = (z ^ (z >> 27u)) * 0x94D049BB133111EBULL;
            return z ^ (z >> 31u);
        };
        for (int p = 1; p < 16; ++p) {
            for (int sq = 0; sq < 64; ++sq) piece[p][sq] = next();
        }
        side = next();
        for (int i = 0; i < 16; ++i) castling[i] = next();
        for (int f = 0; f < 8; ++f) ep_file[f] = next();
    }
};

extern const ZobristKeys kZobrist;

std::uint64_t KeyPiece(Piece piece, Square sq);

// Mirrored square for black piece-square lookup (rank flip, same file).
// The unsigned xor result always fits in an int (squares are 0..63), so the
// narrowing here is well-defined by range even though the types differ.
constexpr int Mirror(int sq) {
    return static_cast<int>(static_cast<unsigned>(sq) ^ 0x38u);
}

const int* PstTable(PieceType type, bool endgame);

// Builds the attacker-side type bitboards expected by bitboards::IsAttacked.
void AttackerTypeBoards(const Position& pos, Color attacker, std::uint64_t* type_bb);

}  // namespace chessboard
