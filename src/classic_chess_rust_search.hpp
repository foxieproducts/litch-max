#pragma once

#include "litch_max/classic_chess_search.hpp"

namespace litch_max::classic_chess::rust_port {

SearchResult Run(void* storage, const mcumax_position& root, const SearchConfig& config,
                 const SearchResult& preliminary);
std::size_t RequiredBytes();

} // namespace litch_max::classic_chess::rust_port
