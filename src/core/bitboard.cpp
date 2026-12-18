// Bitboard primitives implemented on top of generated PDEP/PEXT tables.
//
// Memory discipline: every table is a fixed-size static array in .rodata
// (~215 KB total for both slider kinds); nothing is heap-allocated and nothing
// grows at run time. All functions are pure lookups or single-instruction bit
// tricks (on BMI2 targets).
#include "chessboard/core/bitboard.hpp"

#include "chessboard/core/bitops.hpp"

#include "bitboard_tables.inc"

namespace chessboard::bitboards {
namespace {

// Leaper/pawn attack sets, built once at namespace scope from first principles.
// Also holds reverse-pawn masks: pawns of `by` that could capture onto sq.
struct LeaperTables {
    std::uint64_t knight[64];
    std::uint64_t king[64];
    std::uint64_t pawn_w[64];
    std::uint64_t pawn_b[64];
    // Reverse-pawn threat masks (squares a white/black pawn must sit on to
    // attack `sq`); the classic anti-diagonal / anti-antidiagonal pairs.
    std::uint64_t rev_pawn[2][64];

    constexpr LeaperTables() : knight{}, king{}, pawn_w{}, pawn_b{}, rev_pawn{} {
        for (unsigned sq = 0; sq < 64; ++sq) {
            const unsigned file = sq & 7u;
            const unsigned rank = sq >> 3u;
            // Knight: 8 offsets, filtered to stay on board.
            // The eight L-shaped knight hops: one file plus two ranks, or
            // two files plus one rank. The deltas must interleave 1s and 2s
            // oppositely; a (2,2)-style pairing would produce diagonal hops.
            // Signed deltas are inherent to the hop geometry; the bounds check
            // below keeps every shift in range, so the signed operand here is
            // deliberate (NOLINT acknowledges the tidy warning).
            constexpr int k_df[8] = {1, 2, 2, 1, -1, -2, -2, -1};   // NOLINT(readability-identifier-naming)
            constexpr int k_dr[8] = {2, 1, -1, -2, -2, -1, 1, 2};   // NOLINT(readability-identifier-naming)
            for (int d = 0; d < 8; ++d) {
                const int cf = static_cast<int>(file) + k_df[d];
                const int cr = static_cast<int>(rank) + k_dr[d];
                if (cf >= 0 && cf < 8 && cr >= 0 && cr < 8) {
                    knight[sq] |= 1ULL << (static_cast<unsigned>(cr) * 8u + static_cast<unsigned>(cf));
                }
            }
            // King: 8 neighbours.
            for (int df = -1; df <= 1; ++df) {
                for (int dr = -1; dr <= 1; ++dr) {
                    if (df == 0 && dr == 0) continue;
                    const int cf = static_cast<int>(file) + df;
                    const int cr = static_cast<int>(rank) + dr;
                    if (cf >= 0 && cf < 8 && cr >= 0 && cr < 8) {
                        king[sq] |= 1ULL << (static_cast<unsigned>(cr) * 8u + static_cast<unsigned>(cf));
                    }
                }
            }
            // Pawns: capture attacks only. Double pushes are moves, not
            // attacks, and belong in move generation -- mixing them in here
            // would make check detection see phantom pawn threats.
            if (file > 0 && rank < 7) pawn_w[sq] |= 1ULL << (sq + 7u);
            if (file < 7 && rank < 7) pawn_w[sq] |= 1ULL << (sq + 9u);
            if (file > 0 && rank >= 1) pawn_b[sq] |= 1ULL << (sq - 9u);
            if (file < 7 && rank >= 1) pawn_b[sq] |= 1ULL << (sq - 7u);
            // Reverse pawn attacks: squares holding a pawn that attacks `sq`.
            // Guard conditions keep every shifted index on-board: sq-9/sq+9
            // change file by +/-1 (so the target file must be interior), and
            // sq-7/sq+7 likewise in the other direction.
            if (rank >= 1 && file > 0) rev_pawn[White][sq] |= 1ULL << (sq - 9u);
            if (rank >= 1 && file < 7) rev_pawn[White][sq] |= 1ULL << (sq - 7u);
            if (rank < 7 && file > 0) rev_pawn[Black][sq] |= 1ULL << (sq + 7u);
            if (rank < 7 && file < 7) rev_pawn[Black][sq] |= 1ULL << (sq + 9u);
        }
    }
};

constexpr LeaperTables kLeapers{};

}  // namespace

int PopCount(std::uint64_t bb) { return __builtin_popcountll(bb); }

Square LsbSquare(std::uint64_t bb) {
    // Caller guarantees bb != 0.
    return static_cast<Square>(__builtin_ctzll(bb));
}

Square PopLsb(std::uint64_t& bb) {
    const Square sq = LsbSquare(bb);
    bb &= bb - 1;
    return sq;
}

std::uint64_t RankMask(int rank) {
    return 0xFFULL << static_cast<unsigned>(rank) * 8u;
}

std::uint64_t FileMask(int file) {
    return 0x0101010101010101ULL << static_cast<unsigned>(file);
}

std::uint64_t PawnAttacks(Square sq, Color color) {
    return color == White ? kLeapers.pawn_w[sq] : kLeapers.pawn_b[sq];
}

std::uint64_t KnightAttacks(Square sq) { return kLeapers.knight[sq]; }

std::uint64_t KingAttacks(Square sq) { return kLeapers.king[sq]; }

// Slider attack lookup through the PDEP/PEXT tables.
//   index   = PEXT(blockers, relevant[sq])   -- collision-free by construction
//   attacks = PDEP(compressed[index], ray_mask[sq])
// `blockers` may contain bits outside the slider's rays; PEXT discards them.
std::uint64_t SliderAttacks(Square sq, std::uint64_t blockers,
                            const std::uint64_t (&relevant)[64],
                            const std::uint64_t (&ray_masks)[64],
                            const std::uint32_t (&offsets)[64],
                            const std::uint16_t* compressed) {
    const std::uint64_t index = bitops::Pext(blockers, relevant[sq]);
    const std::uint16_t entry = compressed[offsets[sq] + index];
    return bitops::Pdep(entry, ray_masks[sq]);
}

std::uint64_t BishopAttacks(Square sq, std::uint64_t blockers) {
    return SliderAttacks(sq, blockers, kBishopRelevant, kBishopRayMask, kBishopOffsets,
                         kBishopCompressed);
}

std::uint64_t RookAttacks(Square sq, std::uint64_t blockers) {
    return SliderAttacks(sq, blockers, kRookRelevant, kRookRayMask, kRookOffsets,
                         kRookCompressed);
}

std::uint64_t QueenAttacks(Square sq, std::uint64_t blockers) {
    return BishopAttacks(sq, blockers) | RookAttacks(sq, blockers);
}

bool IsAttacked(Square sq, Color attacker, const std::uint64_t* type_bb,
                std::uint64_t occupied) {
    // Piece-class-aware attack query. Occupancy alone cannot answer this:
    // a ray stopping on an enemy *pawn* is not a rook/bishop threat, so each
    // leaper/slider class is tested only against pieces of its own kind.
    //   type_bb[1..6]: attacker's bitboards indexed by PieceType.
    const std::uint64_t rook_queen = type_bb[Rook] | type_bb[Queen];
    const std::uint64_t bishop_queen = type_bb[Bishop] | type_bb[Queen];
    return (kLeapers.rev_pawn[attacker][sq] & type_bb[Pawn]) |
           (kLeapers.knight[sq] & type_bb[Knight]) |
           (kLeapers.king[sq] & type_bb[King]) |
           (RookAttacks(sq, occupied) & rook_queen) |
           (BishopAttacks(sq, occupied) & bishop_queen);
}

}  // namespace chessboard::bitboards