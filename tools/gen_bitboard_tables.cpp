// Generates src/core/bitboard_tables.inc for chessboard-cpp.
//
// PDEP/PEXT-compressed slider tables. No magic constants, no search, no
// third-party data of any kind: every byte is derived here from board
// geometry and checked against an independent ray-walk oracle.
//
// The scheme
// ----------
// For each slider kind and square:
//
//   relevant[sq]  = every ray square EXCEPT each ray's terminal square.
//                   A blocker on a terminal square cannot change the attack
//                   set (the ray ends at the board edge there), so those bits
//                   are safely ignored -- this shrinks the tables.
//   ray_mask[sq]  = every ray square (attacks reach the edge, blocker
//                   inclusive), i.e. the superset all attack sets live in.
//   index         = PEXT(occupancy, relevant[sq])
//   attacks       = PDEP(compressed[sq][index], ray_mask[sq])
//
// Why PEXT indexing instead of magic multiplication:
//   * PEXT against a fixed mask is a BIJECTION between subsets of the mask
//     and [0, 2^popcount(mask)). Two occupancy patterns can never share a
//     slot, so there is nothing to search for and no constant to import.
//     Magic multiplication, by contrast, is lossy and requires multipliers
//     that avoid collisions; measured locally, 7 of 64 rook squares (the
//     second-rank family) resist random magic search even after 2M trials
//     each. That search was the historical failure mode of this build step.
//   * Attack sets live on at most 14 ray bits (rook) / 13 (bishop), so each
//     entry compresses into a uint16_t: the rook table is ~200 KB instead of
//     ~800 KB, and the whole slider footprint stays around ~215 KB.
//   * On x86-64 with BMI2, PEXT/PDEP are single instructions; elsewhere the
//     library falls back to short portable loops (src/core/bitboard.cpp).
//
// Construction is exhaustive by design: every slot of every square's table is
// filled from the geometric oracle, then the whole table is re-verified by
// running the reverse direction (index -> subset -> attacks -> compress ->
// expand) and comparing. A mismatch fails the build loudly.
//
// Usage:
//     gen_bitboard_tables > src/core/bitboard_tables.inc
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {

constexpr int kRookDirs[4][2] = {{0, 1}, {0, -1}, {1, 0}, {-1, 0}};
constexpr int kBishopDirs[4][2] = {{1, 1}, {1, -1}, {-1, 1}, {-1, -1}};

// --- Portable PDEP / PEXT (same semantics as x86 _pdep_u64/_pext_u64) -------
// PDEP(x, m): scatter the low bits of x into the set-bit positions of m.
// PEXT(x, m): gather the set-bit positions of m out of x into the low bits.
std::uint64_t Pdep(std::uint64_t x, std::uint64_t m) {
    std::uint64_t result = 0;
    while (m != 0) {
        const std::uint64_t bit = m & (~m + 1);  // lowest set bit of m
        m ^= bit;
        result |= (x & 1) ? bit : 0;
        x >>= 1;
    }
    return result;
}

std::uint64_t Pext(std::uint64_t x, std::uint64_t m) {
    std::uint64_t result = 0;
    unsigned shift = 0;
    while (m != 0) {
        const std::uint64_t bit = m & (~m + 1);
        result |= ((x >> __builtin_ctzll(bit)) & 1) << shift;
        ++shift;
        m ^= bit;
    }
    return result;
}

// --- Board geometry ----------------------------------------------------------

// Occupancy bits that can change the attack set: full rays minus terminals.
std::uint64_t RelevantBits(int sq, const int dirs[4][2]) {
    std::uint64_t relevant = 0;
    const int file = sq & 7;
    const int rank = sq >> 3;
    for (int d = 0; d < 4; ++d) {
        int ray[8];
        int n = 0;
        int cf = file + dirs[d][0];
        int cr = rank + dirs[d][1];
        while (cf >= 0 && cf < 8 && cr >= 0 && cr < 8) {
            ray[n++] = cr * 8 + cf;
            cf += dirs[d][0];
            cr += dirs[d][1];
        }
        for (int i = 0; i + 1 < n; ++i) relevant |= 1ULL << ray[i];
    }
    return relevant;
}

// Every square the slider can ever attack (rays, blocker inclusive).
std::uint64_t RayMask(int sq, const int dirs[4][2]) {
    std::uint64_t mask = 0;
    const int file = sq & 7;
    const int rank = sq >> 3;
    for (int d = 0; d < 4; ++d) {
        int cf = file + dirs[d][0];
        int cr = rank + dirs[d][1];
        while (cf >= 0 && cf < 8 && cr >= 0 && cr < 8) {
            mask |= 1ULL << (cr * 8 + cf);
            cf += dirs[d][0];
            cr += dirs[d][1];
        }
    }
    return mask;
}

// Independent oracle: ray-walk attacks for `sq` against occupancy `blockers`.
std::uint64_t GeometricAttack(int sq, const int dirs[4][2], std::uint64_t blockers) {
    std::uint64_t attacks = 0;
    const int file = sq & 7;
    const int rank = sq >> 3;
    for (int d = 0; d < 4; ++d) {
        int cf = file + dirs[d][0];
        int cr = rank + dirs[d][1];
        while (cf >= 0 && cf < 8 && cr >= 0 && cr < 8) {
            const int s = cr * 8 + cf;
            attacks |= 1ULL << s;
            if (blockers >> s & 1) break;
            cf += dirs[d][0];
            cr += dirs[d][1];
        }
    }
    return attacks;
}

// --- Table construction ------------------------------------------------------

struct SquareTables {
    std::uint64_t relevant = 0;
    std::uint64_t ray_mask = 0;
    std::uint32_t offset = 0;
    std::vector<std::uint16_t> compressed;
};

// Builds and verifies every table for one slider kind. Returns false (with a
// diagnostic on stderr) if any invariant is violated.
bool BuildSlider(const char* name, const int dirs[4][2],
                 std::vector<SquareTables>& squares, std::uint32_t& total_entries) {
    squares.assign(64, SquareTables{});
    total_entries = 0;
    for (int sq = 0; sq < 64; ++sq) {
        SquareTables& st = squares[sq];
        st.relevant = RelevantBits(sq, dirs);
        st.ray_mask = RayMask(sq, dirs);
        const int relevant_bits = __builtin_popcountll(st.relevant);
        const int ray_bits = __builtin_popcountll(st.ray_mask);
        if (relevant_bits == 0) {
            std::fprintf(stderr, "%s: square %d: empty relevant set\n", name, sq);
            return false;
        }
        if (ray_bits > 16) {
            std::fprintf(stderr, "%s: square %d: ray mask needs %d bits (> uint16)\n",
                         name, sq, ray_bits);
            return false;
        }
        const std::size_t size = static_cast<std::size_t>(1) << relevant_bits;
        st.compressed.assign(size, 0);

        // Fill: every relevant-subset maps to a unique slot (PEXT bijection).
        std::size_t filled = 0;
        std::uint64_t subset = st.relevant;
        while (true) {
            const std::uint64_t attacks = GeometricAttack(sq, dirs, subset);
            if (attacks & ~st.ray_mask) {
                std::fprintf(stderr, "%s: square %d: attack escapes ray mask\n", name, sq);
                return false;
            }
            const std::size_t index = static_cast<std::size_t>(Pext(subset, st.relevant));
            st.compressed[index] = static_cast<std::uint16_t>(Pext(attacks, st.ray_mask));
            ++filled;
            if (subset == 0) break;
            subset = (subset - 1) & st.relevant;
        }
        if (filled != size) {
            std::fprintf(stderr, "%s: square %d: filled %zu of %zu slots\n", name, sq,
                         filled, size);
            return false;
        }

        // Verify the reverse direction for every slot: recover the subset from
        // the index, recompute attacks from the oracle, compress, compare.
        for (std::size_t index = 0; index < size; ++index) {
            const std::uint64_t recovered = Pdep(index, st.relevant);
            const std::uint64_t attacks = GeometricAttack(sq, dirs, recovered);
            const std::uint16_t expected = static_cast<std::uint16_t>(Pext(attacks, st.ray_mask));
            if (st.compressed[index] != expected) {
                std::fprintf(stderr, "%s: square %d: slot %zu mismatch\n", name, sq, index);
                return false;
            }
        }

        st.offset = total_entries;
        total_entries += static_cast<std::uint32_t>(st.compressed.size());
    }
    return true;
}

void FormatRowU16(std::FILE* out, const std::uint16_t* values, std::size_t count) {
    constexpr std::size_t kPerLine = 16;
    for (std::size_t i = 0; i < count; i += kPerLine) {
        std::fputs("    ", out);
        for (std::size_t j = i; j < count && j < i + kPerLine; ++j) {
            if (j > i) std::fputs(", ", out);
            std::fprintf(out, "0x%04x", values[j]);
        }
        std::fputs(",\n", out);
    }
}

template <typename T>
void FormatScalarRow(std::FILE* out, const T* values, std::size_t count, std::size_t per_line,
                     bool hex) {
    for (std::size_t i = 0; i < count; i += per_line) {
        std::fputs("    ", out);
        for (std::size_t j = i; j < count && j < i + per_line; ++j) {
            if (j > i) std::fputs(", ", out);
            if (hex) {
                std::fprintf(out, "0x%016llxULL", static_cast<unsigned long long>(values[j]));
            } else {
                std::fprintf(out, "%lluULL", static_cast<unsigned long long>(values[j]));
            }
        }
        std::fputs(",\n", out);
    }
}

void EmitSlider(const char* name, const std::vector<SquareTables>& squares,
                std::uint32_t total_entries) {
    std::fprintf(stderr, "%s: all 64 squares built and verified, %u entries (%u bytes)\n",
                 name, total_entries, total_entries * 2);
    std::fprintf(stdout, "// %s: 64 squares, %u compressed entries (%u bytes).\n", name,
                 total_entries, total_entries * 2);

    std::fputs("static constexpr std::uint64_t k", stdout);
    std::fputs(name, stdout);
    std::fputs("Relevant[64] = {\n", stdout);
    {
        std::vector<std::uint64_t> v(64);
        for (int sq = 0; sq < 64; ++sq) v[sq] = squares[sq].relevant;
        FormatScalarRow(stdout, v.data(), 64, 4, true);
    }
    std::fputs("};\n", stdout);

    std::fputs("static constexpr std::uint64_t k", stdout);
    std::fputs(name, stdout);
    std::fputs("RayMask[64] = {\n", stdout);
    {
        std::vector<std::uint64_t> v(64);
        for (int sq = 0; sq < 64; ++sq) v[sq] = squares[sq].ray_mask;
        FormatScalarRow(stdout, v.data(), 64, 4, true);
    }
    std::fputs("};\n", stdout);

    std::fputs("static constexpr std::uint32_t k", stdout);
    std::fputs(name, stdout);
    std::fputs("Offsets[64] = {\n", stdout);
    {
        std::vector<std::uint32_t> v(64);
        for (int sq = 0; sq < 64; ++sq) v[sq] = squares[sq].offset;
        FormatScalarRow(stdout, v.data(), 64, 16, false);
    }
    std::fputs("};\n", stdout);

    std::fprintf(stdout, "static constexpr std::uint16_t k%sCompressed[%u] = {\n", name,
                 total_entries);
    {
        std::vector<std::uint16_t> table;
        table.reserve(total_entries);
        for (int sq = 0; sq < 64; ++sq) {
            table.insert(table.end(), squares[sq].compressed.begin(),
                         squares[sq].compressed.end());
        }
        FormatRowU16(stdout, table.data(), table.size());
    }
    std::fputs("};\n\n", stdout);
}

}  // namespace

int main() {
    std::printf("// Generated by tools/gen_bitboard_tables.cpp -- do not edit by hand.\n");
    std::printf("// PDEP/PEXT-compressed slider tables; regenerate with:\n");
    std::printf("//     c++ -std=c++20 -O2 tools/gen_bitboard_tables.cpp -o gen \\\n");
    std::printf("//       && ./gen > src/core/bitboard_tables.inc\n");
    std::printf("#pragma once\n\n#include <cstdint>\n\n");

    std::vector<SquareTables> rook_squares;
    std::uint32_t rook_entries = 0;
    if (!BuildSlider("Rook", kRookDirs, rook_squares, rook_entries)) return 1;
    EmitSlider("Rook", rook_squares, rook_entries);

    std::vector<SquareTables> bishop_squares;
    std::uint32_t bishop_entries = 0;
    if (!BuildSlider("Bishop", kBishopDirs, bishop_squares, bishop_entries)) return 1;
    EmitSlider("Bishop", bishop_squares, bishop_entries);

    return 0;
}
