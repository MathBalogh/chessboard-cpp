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

const char* PieceTypeName(PieceType type) {
    static const char* kNames[] = {"", "p", "n", "b", "r", "q", "k"};
    return type <= King ? kNames[type] : "?";
}

std::string SquareName(Square sq) {
    return std::string(SquareNameView(sq));
}

} // namespace chessboard