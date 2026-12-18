#include "chessboard/core/types.hpp"


namespace chessboard {

const char* ColorName(Color color) {
    switch (color) {
        case White:
            return "w";
        case Black:
            return "b";
        default:
            return "?";
    }
}

namespace {
// Namespace-scope constant: .clang-tidy's naming rules reserve the kPrefix
// for constants, and a local cannot carry it.
constexpr const char* kPieceTypeNames[] = {"", "p", "n", "b", "r", "q", "k"};
}  // namespace

const char* PieceTypeName(PieceType type) {
    return type <= King ? kPieceTypeNames[type] : "?";
}

std::string SquareName(Square sq) {
    return std::string(SquareNameView(sq));
}

} // namespace chessboard