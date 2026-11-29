#pragma once

#include "litch_max/classic_chess_search.hpp"

namespace litch_max::classic_chess::rust_port {

// Distinguish otherwise identical positions with different numbers of
// remaining real plies eligible for mate-threat extension. The TT checks
// the full key. Leaving its low indexing word intact keeps unrelated slots
// and the original policy's replacement order stable.
inline constexpr uint64_t MateThreatKey(uint64_t positionKey, uint8_t ply, bool enabled) {
    return enabled && ply <= 2U ? positionKey ^ (uint64_t{3U - ply} << 60U) : positionKey;
}

SearchResult Run(void* storage, const mcumax_position& root, const SearchConfig& config,
                 const SearchResult& preliminary, const detail::RootPartition* partition = nullptr);
std::size_t RequiredBytes();

} // namespace litch_max::classic_chess::rust_port
