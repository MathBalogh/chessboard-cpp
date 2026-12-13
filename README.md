# chessboard-cpp

A dependency-free **C++20 static library** providing the fundamentals every
chess engine needs: bitboard move generation, a make/unmake position with
incremental Zobrist hashing and FEN/SAN (de)serialization, and an incremental
tapered evaluation cache. The pieces are deliberately boring and verifiable --
tested against perft counts, differential oracles, and sanitizers -- because a
foundation you have to trust is worth less than one you can check. Engine code
(alpha-beta tree search, transposition table, quiescence, evaluators) is
intentionally absent -- bring your own, or start from one built on this.

The design goal is **extremely low memory consumption and high speed**:
fixed-size static tables (~215 KB of .rodata, all precomputed at build time),
zero heap growth in hot paths, no exceptions on the move-generation path, and
a small POD-friendly API so engines built on top can be as large or as small
as they want.

## Design authority

`chessboard-cpp` is the foundation; downstream engines (e.g. `proelior`) adapt
to it, not the other way around. The public headers under `include/chessboard/`
are the contract; everything else is implementation detail.

## Layout

```
include/chessboard/
  core/      types.hpp       squares, moves, colors, pieces (constexpr helpers)
             bitops.hpp      portable PDEP/PEXT (BMI2 intrinsics when available)
             bitboard.hpp    popcount, attack sets, PDEP/PEXT slider attacks
             board.hpp       Position: make/unmake, Zobrist, FEN, legality
             pst.hpp         piece-square tables + material/phase constants
src/core/    board.cpp (make/unmake, legality, SEE), fen.cpp (FEN I/O),
             san.cpp (SAN I/O), bitboard.cpp, internal.hpp (shared private API)
examples/    rogue_move (random legal play in SAN) and tree_search (minimal
             negamax engine demonstrating the full integration contract)
tests/       CTest suite: perft, Zobrist/FEN round-trips, make/unmake, SAN,
             SEE, check-filter differential tests, repetition rings,
             public-API link test
tools/       gen_bitboard_tables.cpp (table regeneration), bench.cpp (throughput)
cmake/       chessboardConfig.cmake.in -- find_package support after install
```

## Build

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCHESSBOARD_BUILD_TESTS=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

Options: `CHESSBOARD_BUILD_TESTS` (default OFF) builds the regression suite;
`CHESSBOARD_BUILD_TOOLS` (default OFF) builds `gen_bitboard_tables` (regenerates
`src/core/bitboard_tables.inc` from board geometry, verified against an
independent ray-walk oracle), `bench` (perft throughput benchmark) and
`rogue_move` (random legal play, useful as a manual smoke test):

```sh
cmake -S . -B build -DCHESSBOARD_BUILD_TOOLS=ON
./build/bench
./build/rogue_move --seed 42      # plays a full random game in SAN
```

The library installs cleanly for downstream `find_package(chessboard)` use:

```sh
cmake --install build --prefix /some/prefix
```

The library target is `chessboard`. Link against it from a parent project:

```cmake
add_subdirectory(chessboard-cpp)
target_link_libraries(my_engine PRIVATE chessboard::chessboard)
```

Formatting and linting mirror the direct-c conventions: `.clang-format`,
`.clang-tidy` (bugprone/cert/analyzer + identifier naming), and the CMake
targets `clang-format`, `tidy-fix`, and `lint`.

## Memory & speed notes

- All lookup tables are fixed `static constexpr` arrays; nothing is allocated
  until a caller asks for it (FEN strings, etc.). The slider attack tables are
  the bulk of the footprint: rook 102400 entries (200 KB) + bishop 5248
  entries (10 KB), stored PEXT-compressed into `uint16_t`. The index
  `PEXT(occupancy, relevant)` is a bijection, so tables are collision-free by
  construction -- no magic constants, no search, and no third-party data.
- `Position` is a flat struct of bitboards and counters (192 bytes measured),
  safe to copy by value.
- Zobrist keys and piece-square values live in one generated table each.
- Move generation is pseudo-legal plus a king-safety filter; no allocation and
  no virtual calls on the hot path. When the side to move is in check, only
  captures of the checker, interpositions and king moves are even considered
  -- checked positions skip nearly all scratch make/unmake work.
- `Position::TaperedScore()` gives material + PSTs tapered by phase in O(1);
  engines can extend or replace it with HCE/NNUE/linear evaluations.

## Value semantics & thread safety

`Position`, `Frame`, and `RepetitionRing` are all trivially copyable flat
structs: copying one is a memcpy of plain data, and every cache (Zobrist key,
material, phase, tapered eval) travels with the copy. There is no hidden
mutable state -- no reference counts, no lazily filled caches, no global
scratch -- so the contract is simple: **a `Position` may be read from any
number of threads concurrently, and each thread may freely mutate its own
copy** (generating moves, making and unmaking, parsing FEN). Sharing one
`Position` across threads while any of them mutates it is a data race, exactly
as with any other mutable struct; give each thread its own copy or serialize
access. The library itself never writes to shared state at runtime, so static
initialization of the lookup tables is thread-safe by construction.