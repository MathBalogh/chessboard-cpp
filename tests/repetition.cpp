// Repetition detection: caller-owned Zobrist key rings.
//
// Position deliberately carries no history, so these tests exercise the ring
// contract directly (Push/CountKey/IsRepetition) plus the key protocol search
// code is expected to follow: push the current key before each make, restore
// the previous key on unmake.
#include <cstdint>

#include "chessboard/core/board.hpp"
#include "chessboard/core/move.hpp"
#include "harness.h"

namespace {

using chessboard::Move;
using chessboard::Position;

// Push every key along a shuffle-back-and-forth path and confirm the return
// visit registers as a repetition while the threshold logic stays honest.
CHESSBOARD_TEST(repetition_detects_shuffle_back_and_forth) {
    Position pos = Position::StartPosition();
    Position::RepetitionRing ring;
    ring.Push(pos.Key());  // Root position key.

    // Nf3 Nf6 Ng1 Ng8 -- knights out and back, landing exactly on the root
    // position. Every piece must return home and the ply count must be even:
    // the side-to-move bit is part of the key, so an odd path can never
    // reproduce the root key.
    for (std::string_view san : {"Nf3", "Nf6", "Ng1", "Ng8"}) {
        Position next;
        if (pos.PlaySan(san, next) != chessboard::MoveResult::Success) {
            throw tests::TestFailure("SAN sequence failed");
        }
        pos = next;
    }
    ring.Push(pos.Key());  // Key after Ng8: identical to the root.

    if (!Position::IsRepetition(pos.Key(), ring)) {
        throw tests::TestFailure("return to a seen position not detected");
    }
    if (Position::CountKey(pos.Key(), ring) != 2) {
        throw tests::TestFailure("expected exactly two occurrences of the root key");
    }
    // Three occurrences required: only two so far.
    if (Position::IsRepetition(pos.Key(), ring, 3)) {
        throw tests::TestFailure("repetition threshold off-by-one");
    }
}

// The make/unmake protocol: push the child key, unmake, and the parent key is
// still findable while unrelated keys never are.
CHESSBOARD_TEST(repetition_ring_tracks_make_unmake_protocol) {
    Position pos = Position::StartPosition();
    Position::RepetitionRing ring;
    ring.Push(pos.Key());

    Move moves[256];
    const int n = pos.GenerateLegalMoves(std::span{moves});
    if (n <= 0) throw tests::TestFailure("no moves generated");

    Position::Frame frame;
    const std::uint64_t key_before = pos.Key();
    if (!pos.MakeMove(moves[0], frame)) {
        throw tests::TestFailure("MakeMove failed");
    }
    ring.Push(pos.Key());  // Child key.
    pos.UnmakeMove(frame);

    // Unmaking restores key_before exactly, so re-pushing it and querying
    // works, and an unrelated key is never reported.
    ring.Push(key_before);
    if (!Position::IsRepetition(key_before, ring)) {
        throw tests::TestFailure("parent key lost from ring");
    }
    if (Position::IsRepetition(key_before ^ 0xDEADBEEFULL, ring)) {
        throw tests::TestFailure("unrelated key reported as repetition");
    }
}

// The ring must evict oldest-first once full and keep counting correctly
// across the wrap. Built synthetically so the test does not depend on any
// particular slot layout beyond the documented Push semantics.
CHESSBOARD_TEST(repetition_ring_evicts_oldest_when_full) {
    Position::RepetitionRing ring;
    constexpr std::uint64_t kConst = 0x9E3779B97F4A7C15ULL;
    // Fill completely with unique keys.
    for (std::uint64_t i = 1; i <= Position::RepetitionRing::kMaxSlots; ++i) {
        ring.Push(i * kConst);
    }
    if (ring.count != Position::RepetitionRing::kMaxSlots) {
        throw tests::TestFailure("ring did not fill");
    }
    // Slot 0 holds key 1*kConst (the oldest). One more push evicts it.
    const std::uint64_t newest = 0x1234567890ABCDEFull;
    ring.Push(newest);
    if (Position::CountKey(kConst, ring) != 0) {
        throw tests::TestFailure("oldest key survived eviction");
    }
    if (Position::CountKey(newest, ring) != 1) {
        throw tests::TestFailure("newest key missing after wrap");
    }
    // One occurrence is below the default threshold of two; asking for one
    // makes it a repetition.
    if (Position::IsRepetition(newest, ring)) {
        throw tests::TestFailure("single occurrence passed the default threshold");
    }
    if (!Position::IsRepetition(newest, ring, 1)) {
        throw tests::TestFailure("times=1 threshold ignored");
    }
    // An untouched middle key is still present.
    const std::uint64_t middle = (Position::RepetitionRing::kMaxSlots / 2) * kConst;
    if (Position::CountKey(middle, ring) != 1) {
        throw tests::TestFailure("middle key lost across wrap");
    }
}

// Empty ring: nothing is ever a repetition, and thresholds behave sanely.
CHESSBOARD_TEST(repetition_empty_ring_reports_none) {
    Position::RepetitionRing ring;
    if (Position::IsRepetition(42, ring)) {
        throw tests::TestFailure("empty ring reported a repetition");
    }
    if (Position::CountKey(42, ring) != 0) {
        throw tests::TestFailure("empty ring counted a key");
    }
}

}  // namespace
