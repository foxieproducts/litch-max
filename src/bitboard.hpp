// SPDX-License-Identifier: MPL-2.0
// Copyright (c) Foxie Products, LLC
#pragma once

#include <cstdint>

namespace litch_max::bitboard {

// All callers enumerate occupied bits in ascending square order.
inline std::uint8_t FirstSquare(std::uint64_t mask) {
    if (!mask) return 64;
#if (defined(__GNUC__) || defined(__clang__)) && !defined(LITCH_MAX_PORTABLE_BITS)
    return static_cast<std::uint8_t>(__builtin_ctzll(mask));
#else
    std::uint8_t square = 0;
    while ((mask & 1U) == 0) {
        mask >>= 1U;
        ++square;
    }
    return square;
#endif
}

inline unsigned Count(std::uint64_t mask) {
#if (defined(__GNUC__) || defined(__clang__)) && !defined(LITCH_MAX_PORTABLE_BITS)
    return static_cast<unsigned>(__builtin_popcountll(mask));
#else
    unsigned count = 0;
    while (mask) {
        mask &= mask - 1U;
        ++count;
    }
    return count;
#endif
}

} // namespace litch_max::bitboard
