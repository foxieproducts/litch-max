#pragma once
#include <cstdint>
namespace litch_max::classic_chess::detail {
struct RootPartition {
    const uint16_t* sortedMoves;
    uint16_t count;
    uint8_t lane;
    bool Allows(uint16_t move) const {
        for (unsigned i = lane; i < count; i += 2U)
            if (sortedMoves[i] == move)
                return true;
        return false;
    }
    uint64_t Salt() const { return uint64_t(0xA7U + lane) << 52U; }
};
} // namespace litch_max::classic_chess::detail
