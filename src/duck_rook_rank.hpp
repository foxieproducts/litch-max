#pragma once

#include <cstdint>

namespace litch_max::duck_chess_search_internal {
namespace duck_rook_rank_detail {

inline constexpr std::uint32_t kRepresentativeCount = 10U;
inline constexpr std::uint32_t kSquaresPerKing = 64U * 64U;
inline constexpr std::uint32_t kEntryCount = kRepresentativeCount * kSquaresPerKing;
inline constexpr std::uint32_t kDataBytes = (kEntryCount * 5U + 7U) / 8U;

constexpr std::uint8_t transform(std::uint8_t square, unsigned symmetry) {
    const unsigned rank = square / 8U;
    const unsigned file = square % 8U;
    unsigned outRank = rank;
    unsigned outFile = file;
    switch (symmetry) {
        case 1U: outRank = file; outFile = 7U - rank; break;
        case 2U: outRank = 7U - rank; outFile = 7U - file; break;
        case 3U: outRank = 7U - file; outFile = rank; break;
        case 4U: outFile = 7U - file; break;
        case 5U: outRank = 7U - rank; break;
        case 6U: outRank = file; outFile = rank; break;
        case 7U: outRank = 7U - file; outFile = 7U - rank; break;
        default: break;
    }
    return static_cast<std::uint8_t>(outRank * 8U + outFile);
}

constexpr std::uint8_t canonicalize(std::uint8_t square,
                                    std::uint8_t attackingKing,
                                    std::uint8_t rook,
                                    std::uint8_t& outKing,
                                    std::uint8_t& outRook) {
    unsigned rank = square / 8U, file = square % 8U;
    unsigned kingRank = attackingKing / 8U, kingFile = attackingKing % 8U;
    unsigned rookRank = rook / 8U, rookFile = rook % 8U;
    if (rank > 3U) {
        rank = 7U - rank;
        kingRank = 7U - kingRank;
        rookRank = 7U - rookRank;
    }
    if (file > 3U) {
        file = 7U - file;
        kingFile = 7U - kingFile;
        rookFile = 7U - rookFile;
    }
    if (rank > file) {
        const unsigned swapRank = rank; rank = file; file = swapRank;
        const unsigned swapKing = kingRank; kingRank = kingFile; kingFile = swapKing;
        const unsigned swapRook = rookRank; rookRank = rookFile; rookFile = swapRook;
    }
    outKing = static_cast<std::uint8_t>(kingRank * 8U + kingFile);
    outRook = static_cast<std::uint8_t>(rookRank * 8U + rookFile);
    return static_cast<std::uint8_t>(rank * (7U - rank) / 2U + file);
}

} // namespace duck_rook_rank_detail

namespace duck_rook_rank_detail {
#include "duck_rook_rank_data.inc"
} // namespace duck_rook_rank_detail

static_assert(sizeof(duck_rook_rank_detail::kDuckRookRankData) ==
              duck_rook_rank_detail::kDataBytes);

// Ranks are sufficient winning certificates for a three-piece KR v K layout
// with no castling rights and a Duck already on an empty square. Zero means
// invalid input or an uncertified layout. Squares use a8 == 0.
constexpr std::uint8_t RookWinRank(std::uint8_t attackingKing,
                                   std::uint8_t rook,
                                   std::uint8_t loneKing) {
    if (attackingKing >= 64U || rook >= 64U || loneKing >= 64U ||
        attackingKing == rook || attackingKing == loneKing || rook == loneKing) return 0U;
    std::uint8_t canonicalAttackingKing = 0U, canonicalRook = 0U;
    const auto rep = duck_rook_rank_detail::canonicalize(loneKing, attackingKing, rook,
                                                          canonicalAttackingKing, canonicalRook);
    if (rep >= duck_rook_rank_detail::kRepresentativeCount) return 0U;
    const std::uint32_t index = (static_cast<std::uint32_t>(rep) * 64U + canonicalAttackingKing) * 64U + canonicalRook;
    const std::uint32_t bitOffset = index * 5U;
    const std::uint32_t byteOffset = bitOffset / 8U;
    const unsigned shift = bitOffset % 8U;
    std::uint16_t pair = duck_rook_rank_detail::kDuckRookRankData[byteOffset];
    if (byteOffset + 1U < duck_rook_rank_detail::kDataBytes) {
        pair |= static_cast<std::uint16_t>(duck_rook_rank_detail::kDuckRookRankData[byteOffset + 1U]) << 8U;
    }
    return static_cast<std::uint8_t>((pair >> shift) & 0x1FU);
}

} // namespace litch_max::duck_chess_search_internal
