#pragma once

#include "mcu-max-position.h"

namespace litch_max::classic_chess::internal {

// Static exchange evaluation of a generated move, from the mover's side.
// Uses the pinned Rust engine's SEE values and promotion/capture semantics.
int RustStaticExchange(const mcumax_position& position, mcumax_position_move move);

} // namespace litch_max::classic_chess::internal
