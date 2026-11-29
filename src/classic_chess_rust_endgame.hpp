#pragma once

#include <mcu-max-position.h>

namespace litch_max::classic_chess::internal {

// Static centipawns for the side to move. The caller owns draw adjudication.
// Pawns or non-king material on both sides leave score untouched for NNUE.
// With incremental piece counts, call only when either side has one piece.
bool TryRustLoneKing(const mcumax_position& position, int& score);

} // namespace litch_max::classic_chess::internal
