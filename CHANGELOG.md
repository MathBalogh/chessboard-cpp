# Changelog

All notable changes to this project are documented here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and the project
adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

### Fixed
- Move generation: the castling emitter wrote `out[count++]` without the
  capacity guard every other emitter has, so generating into a caller span
  smaller than the full legal-move count could overflow it on castling-rich
  positions (found by clang-analyzer; regression test added that sweeps every
  span size against kiwipete and checks truncated output is a clean prefix).

### Added
- `tests/positions.h`: the standard perft positions (FEN + reference leaf
  counts) now live in one header shared by the regression suite and the bench
  tool, so both measure and verify the same positions from a single audited
  literal.
- Castling-rights bit constants are now part of the public API:
  `Position::kCastleK/kCastleQ/kCastlek/kCastleq` and `Position::AnyRights`,
  so callers can test or clear individual rights without hardcoding magic
  numbers like `rights & 1`. Internal aliases in `internal.hpp` are asserted
  equal to the public layout at compile time.
- FEN parser hardening: trailing junk after the fullmove number is rejected
  (only trailing spaces tolerated), and an empty castling field ("w  -") no
  longer parses as "no rights". Pawns on the first/last rank remain allowed
  by design -- the parser validates structure, not reachability.
- `Position::MoveOrderScore`: MVV-LVA ordering weight for captures and
  promotions (quiet moves score 0; checks deliberately unscored).
- `std::span<Move>` overloads of `GenerateLegalMoves` / `GenerateCaptures`;
  all in-repo call sites use the span form.
- `Position::RepetitionRing` with `IsRepetition` / `CountKey`: caller-owned
  Zobrist key history for draw detection. History lives outside `Position`,
  so copies stay cheap and trivially copyable.
- 8x8 mailbox interop helpers in `types.hpp`: `MailboxIndex/Rank/File` and
  `SquaresFromMailbox` / `SquaresToMailbox`.
- MSVC BMI2 path in `bitops.hpp`: runtime CPUID probe selects the PDEP/PEXT
  intrinsics on `_M_X64`; portable loops are now MSVC-compatible.
- README section "Value semantics & thread safety".
- `bench --csv` mode for machine-readable throughput tracking.
- Per-group CTest registration (perft, zobrist, fen, makeunmake, san, see,
  apifeature, checkfilter, repetition, bench) plus a test-filter argument.
- `examples/tree_search.cpp`: a minimal negamax + alpha-beta engine showing
  the intended integration shape -- value-semantics search copies, span-based
  generation, MVV-LVA ordering via MoveOrderScore, and the RepetitionRing
  push/restore protocol.

## [1.0.0] - 2026-12-11

Initial public release.

### Added
- Bitboard move generation with incremental Zobrist hashing, legal/capture
  generators with a check-aware filter, and a targeted `IsLegal` fast path.
- Make/unmake via POD frames; incremental material/phase/tapered-eval caches.
- FEN and SAN (de)serialization, static exchange evaluation (SEE),
  insufficient-material and attacked-square queries.
- Portable PDEP/PEXT bit operations with an x86-64 BMI2 fast path.
- CMake install support (`find_package(chessboard)`), regression suite,
  perft benchmark, and a random-play example.
