// Port of Jan Blaha's ESP32 Rust Chess, crates/chess-engine/src/endgame.rs
// at 86d351b5ce89d990fbda38f4ac86dda63473ddb5. See vendor/esp32-rust-chess/.
#include "classic_chess_rust_endgame.hpp"

#include <algorithm>
#include <cstdlib>

namespace litch_max::classic_chess::internal {
namespace {

int Manhattan(int a, int b) {
    return std::abs((a & 7) - (b & 7)) + std::abs((a >> 4) - (b >> 4));
}

int CenterDistance(int coordinate) {
    return std::max(3 - coordinate, coordinate - 4);
}

} // namespace

bool TryRustLoneKing(const mcumax_position& position, int& score) {
    unsigned strong = 0;
    int material = 0;
    bool major = false;
    bool knight = false;
    bool lightBishop = false;
    bool darkBishop = false;
    for (unsigned square = 0; square < 128; square = (square + 9U) & ~8U) {
        const unsigned piece = position.board[square];
        const unsigned kind = piece & 7U;
        if (kind == MCUMAX_EMPTY || kind == MCUMAX_KING) continue;
        const unsigned side = piece & (MCUMAX_BOARD_WHITE | MCUMAX_BOARD_BLACK);
        if (strong != 0 && strong != side) return false;
        strong = side;
        switch (kind) {
            case MCUMAX_QUEEN: material += 900; major = true; break;
            case MCUMAX_ROOK: material += 500; major = true; break;
            case MCUMAX_KNIGHT: material += 320; knight = true; break;
            case MCUMAX_BISHOP:
                material += 330;
                // The 0x88 board starts on a8, a light square.
                if (((square ^ (square >> 4U)) & 1U) == 0) lightBishop = true;
                else darkBishop = true;
                break;
            default: return false; // A pawn of either color leaves this case to NNUE.
        }
    }

    const bool bothBishopColors = lightBishop && darkBishop;
    const bool bishopAndKnight = (lightBishop || darkBishop) && knight;
    if (!major && !bothBishopColors && !bishopAndKnight) {
        score = 0;
        return true;
    }

    const unsigned strongIndex = strong == MCUMAX_BOARD_WHITE ? 0U : 1U;
    const int strongKing = position.king_square[strongIndex];
    const int weakKing = position.king_square[1U - strongIndex];
    const int edge = CenterDistance(weakKing & 7) + CenterDistance(weakKing >> 4);
    int push = 20 * edge;
    if (!major && knight && !bothBishopColors) {
        const int cornerA = lightBishop ? 0x00 : 0x70;
        const int cornerH = lightBishop ? 0x77 : 0x07;
        const int closest = std::min(Manhattan(weakKing, cornerA), Manhattan(weakKing, cornerH));
        push = 10 * edge + 40 * (14 - closest);
    }
    const int close = 10 * (14 - Manhattan(strongKing, weakKing));
    const int value = 2000 + material + push + close;
    score = position.side == strong ? value : -value;
    return true;
}

} // namespace litch_max::classic_chess::internal
