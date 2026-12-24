// SPDX-License-Identifier: MPL-2.0
// Copyright (c) Foxie Products, LLC
#include "litch_max/chess_notation.hpp"
#include "litch_max/duck_chess_rules.hpp"
#include "../../src/bitboard.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <type_traits>

using namespace litch_max;

static_assert(std::is_trivially_copyable_v<UciMove> && sizeof(UciMove) == 6);
static_assert(std::is_trivially_copyable_v<DuckChessFen>);

static void Check(bool ok, int line) {
    if (!ok) {
        std::fprintf(stderr, "Failed notation check at line %d\n", line);
        std::exit(EXIT_FAILURE);
    }
}
#define CHECK(expr) Check((expr), __LINE__)

int main() {
    ParsedUciMove parsed;
    CHECK(!TryParseUciMove(nullptr, parsed));
    for (const char* invalid : {"", "e", "e2", "e2e", "e2i4", "e2e4k", "e7e8qq"}) {
        CHECK(!TryParseUciMove(invalid, parsed));
    }

    UciMove move;
    CHECK(move.Empty() && move == nullptr);
    CHECK(TryFormatUciMove(52, 36, '\0', move) && move == "e2e4");
    const auto queued = move;
    CHECK(TryFormatUciMove(12, 4, 'Q', move) && move == "e7e8q");
    CHECK(TryParseUciMove(move.CStr(), parsed) && parsed.hasPromotion &&
          parsed.promotionSuffixLower == 'q' && parsed.fromSquare == 12 && parsed.toSquare == 4);
    CHECK(!TryFormatUciMove(64, 0, '\0', move) && !TryFormatUciMove(0, 1, 'p', move));
    CHECK(!move.Assign("e7e8qq") && !move.Append("x") && !move.Assign({"a\0b", 3}));
    CHECK(move == "e7e8q" && move.Size() == 5 && move.CStr()[5] == '\0');
    CHECK(move.Format("%s%s", "e2", "e4") && move == queued);
    CHECK(!move.Format("%s", "e7e8qq") && move == queued);
    CHECK(move.Assign(move.View().substr(2)) && move.Append(move.View()) && move == "e4e4");
    move.Clear();
    CHECK(move.Empty() && queued == "e2e4");
    for (unsigned from = 0; from < 64; ++from) {
        for (unsigned to = 0; to < 64; ++to) {
            CHECK(TryFormatUciMove(from, to, '\0', move) && TryParseUciMove(move.CStr(), parsed));
            CHECK(parsed.fromSquare == from && parsed.toSquare == to && !parsed.hasPromotion);
        }
    }

    const std::string limit(FEN_BUFFER_CAPACITY - 1, 'x');
    DuckChessFen fen;
    CHECK(fen.Assign(limit) && fen.CStr()[limit.size()] == '\0');
    CHECK(!fen.PushBack('y') && !fen.Append("y") && !fen.Assign(limit + "y"));
    CHECK(fen.View() == limit);
    const auto saved = fen;
    fen.Clear();
    CHECK(fen.Empty() && fen.CStr()[0] == '\0' && saved.View() == limit);
    CHECK(fen.Append("8/8") && fen.PushBack('/') && !fen.PushBack('\0'));
    CHECK(fen.Append(fen.View()) && fen.View() == "8/8/8/8/");
    DuckChessMoveResult result;
    CHECK(TryApplyDuckMove("4k3/8/8/8/8/8/4R3/4K3 w - - 4294967295 4294967295", 32, "e2e3", result));
    CHECK(result.resultingFen.View() == "4k3/8/8/8/8/4R3/8/4K3 b - - 4294967295 4294967295");

    CHECK(bitboard::FirstSquare(0) == 64 && bitboard::Count(0) == 0);
    for (unsigned i = 0; i < 64; ++i) {
        const auto mask = UINT64_MAX << i;
        CHECK(bitboard::FirstSquare(mask) == i && bitboard::Count(mask) == 64 - i);
    }
}
