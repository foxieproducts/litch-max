#pragma once

#include <cstddef>
#include <cstdint>

#include "litch_max/types.hpp"

namespace litch_max {

inline bool IsUciFileChar(const char c) {
    return c >= 'a' && c <= 'h';
}

inline bool IsUciRankChar(const char c) {
    return c >= '1' && c <= '8';
}

inline bool IsUciPromotionSuffix(const char c) {
    return c == 'q' || c == 'r' || c == 'b' || c == 'n' || c == 'Q' || c == 'R' || c == 'B' || c == 'N';
}

inline char NormalizeUciPromotionSuffixLower(const char c) {
    if (c >= 'A' && c <= 'Z') {
        return static_cast<char>(c - 'A' + 'a');
    }
    return c;
}

// Converts a UCI square (e.g. "e2") to the project square index (0=a8 .. 63=h1).
// Only the first two characters are consumed.
inline bool TryParseUciSquare(const char* s, uint8_t& outSquare) {
    // Check the first character before reading the rank of a short C string.
    if (!s || !IsUciFileChar(s[0]) || !IsUciRankChar(s[1])) {
        return false;
    }

    const uint8_t file = static_cast<uint8_t>(s[0] - 'a');
    const uint8_t rankFromTop = static_cast<uint8_t>('8' - s[1]);

    if (file >= 8 || rankFromTop >= 8) {
        return false;
    }

    outSquare = static_cast<uint8_t>(rankFromTop * 8 + file);
    return true;
}

inline bool TryFormatUciSquare(const uint8_t square, char* out, const std::size_t outSize) {
    if (out == nullptr || outSize < 3) {
        return false;
    }
    if (square >= 64) {
        out[0] = '\0';
        return false;
    }

    const uint8_t file = static_cast<uint8_t>(square % 8);
    const uint8_t rankFromTop = static_cast<uint8_t>(square / 8);

    out[0] = static_cast<char>('a' + file);
    out[1] = static_cast<char>('8' - rankFromTop);
    out[2] = '\0';
    return true;
}

struct ParsedUciMove {
    uint8_t fromSquare = 0;
    uint8_t toSquare = 0;
    char promotionSuffixLower = '\0';
    bool hasPromotion = false;
};

// Parses "e2e4" or "e7e8q". Strict: only lengths 4 and 5 are accepted.
inline bool TryParseUciMove(const char* s, ParsedUciMove& out) {
    uint8_t from = 0;
    uint8_t to = 0;
    if (!TryParseUciSquare(s, from)) {
        return false;
    }
    if (!TryParseUciSquare(s + 2, to)) {
        return false;
    }

    const char suffix = s[4];
    if (suffix && (!IsUciPromotionSuffix(suffix) || s[5])) {
        return false;
    }
    out = {from, to, NormalizeUciPromotionSuffixLower(suffix), suffix != '\0'};
    return true;
}

inline bool TryFormatUciMove(const uint8_t fromSquare,
                             const uint8_t toSquare,
                             const char promotionSuffixOrNull,
                             UciMove& outUci) {
    char text[6]{};
    if (!TryFormatUciSquare(fromSquare, text, 3) ||
        !TryFormatUciSquare(toSquare, text + 2, 3) ||
        (promotionSuffixOrNull && !IsUciPromotionSuffix(promotionSuffixOrNull))) {
        return false;
    }
    text[4] = NormalizeUciPromotionSuffixLower(promotionSuffixOrNull);
    return outUci.Assign(text);
}

} // namespace litch_max
