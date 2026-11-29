#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include <mcu-max-position.h>

namespace litch_max::classic_chess::internal {

// Port of search.rs::score_move/update_histories at j3corre/esp32-rust-chess
// 86d351b5. Use 0x88 square coordinates, including MCUMAX_SQUARE_INVALID when
// there is no previous move. Both capacities apply the same history updates.
template<bool Full>
class BasicRustMoveHistory {
public:
    void Clear();

    int32_t Score(const mcumax_position& position, mcumax_position_move move,
                  mcumax_position_move first, mcumax_position_move second,
                  uint8_t previousTarget = MCUMAX_SQUARE_INVALID) const;

    // Inputs are in selection order from the parent, with the cutoff included.
    // As in Rust, only the cutoff's capture class is rewarded or penalized.
    void UpdateCutoff(const mcumax_position& position, const mcumax_position_move* tried,
                      size_t count, mcumax_position_move cutoff, int depth,
                      uint8_t previousTarget = MCUMAX_SQUARE_INVALID);
    void UpdateTried(const mcumax_position& position, mcumax_position_move move,
                     mcumax_position_move cutoff, int depth,
                     uint8_t previousTarget = MCUMAX_SQUARE_INVALID);

private:
    std::array<int16_t, Full ? 2 * 6 * 64 : 64> m_quiet{};
    std::array<int16_t, Full ? 2 * 6 * 64 * 6 : 64> m_capture{};
    std::array<int16_t, Full ? 2 * 64 * 64 : 64> m_butterfly{};
    std::array<int16_t, Full ? 64 * 64 : 64> m_continuation{};
};

// Four independent 64-cell projections preserve category boundaries. Each
// untagged collision shares a history entry, so ordering can differ from Rust.
using CompactRustMoveHistory = BasicRustMoveHistory<false>;
using FullRustMoveHistory = BasicRustMoveHistory<true>;
static_assert(sizeof(CompactRustMoveHistory) == 512);
static_assert(sizeof(FullRustMoveHistory) == 35328);
#if defined(LITCH_MAX_RUST_FULL_HISTORY) && LITCH_MAX_RUST_FULL_HISTORY
using RustMoveHistory = FullRustMoveHistory;
#else
using RustMoveHistory = CompactRustMoveHistory;
#endif

uint8_t RustLmrReduction(int depth, int played);

} // namespace litch_max::classic_chess::internal
