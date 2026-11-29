#pragma once

#include <cstdint>

#include <mcu-max-position.h>

namespace litch_max::classic_chess::internal {

// One accumulator per perspective. Piece arguments use the position ABI and
// must be occupied. Squares are on-board 0x88 coordinates (a8 = 0).
struct alignas(16) NnueAccumulator {
    int16_t lanes[2][128];
    uint8_t pieceCount;

    void Reset(const mcumax_position& position);
    void Add(uint8_t piece, uint8_t square);
    void Remove(uint8_t piece, uint8_t square);
    void Replace(uint8_t removedPiece, uint8_t from, uint8_t addedPiece, uint8_t to);

    // Centipawns from the perspective of MCUMAX_BOARD_WHITE or MCUMAX_BOARD_BLACK.
    int Evaluate(uint8_t boardSide) const;
};

} // namespace litch_max::classic_chess::internal
