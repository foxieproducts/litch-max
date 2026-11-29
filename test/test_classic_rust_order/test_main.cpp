#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <limits>

#include "../../src/classic_chess_fen.hpp"
#include "../../src/classic_chess_move_order.hpp"
#include "../../src/classic_chess_rust_order.hpp"

namespace {

using namespace litch_max::classic_chess::internal;
using namespace litch_max;

constexpr char START[] = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";

void Check(bool condition, const char* label) {
    if (!condition) {
        std::fprintf(stderr, "[RUST_ORDER] %s\n", label);
        std::exit(1);
    }
}

uint8_t Square(const char* name) {
    return static_cast<uint8_t>((('8' - name[1]) << 4) | (name[0] - 'a'));
}

mcumax_position_move Move(const char* uci) {
    if (!uci) return INVALID_MOVE;
    uint8_t promotion = 0;
    if (uci[4]) {
        switch (uci[4]) {
            case 'n': promotion = MCUMAX_KNIGHT; break;
            case 'b': promotion = MCUMAX_BISHOP; break;
            case 'r': promotion = MCUMAX_ROOK; break;
            case 'q': promotion = MCUMAX_QUEEN; break;
            default: Check(false, uci);
        }
    }
    return {Square(uci), Square(uci + 2), promotion};
}

mcumax_position Position(const char* fen) {
    mcumax_position position{};
    mcumax_struct snapshot{};
    Check(TryParseFen(fen, snapshot) && mcumax_position_import(&position, &snapshot), fen);
    return position;
}

struct ExpectedScore { const char* uci; int32_t score; };

template<class History>
void CheckScores(const char* fen, const char* previous, int depth, unsigned repeat,
                 std::initializer_list<const char*> tried,
                 std::initializer_list<ExpectedScore> expected,
                 const char* first = nullptr, const char* second = nullptr) {
    const auto position = Position(fen);
    const uint8_t previousTarget = previous ? Square(previous + 2) : MCUMAX_SQUARE_INVALID;
    std::array<mcumax_position_move, 8> moves{};
    size_t count = 0;
    for (const char* name : tried) moves[count++] = Move(name);
    History history;
    for (unsigned i = 0; count && i < repeat; ++i) {
        history.UpdateCutoff(position, moves.data(), count, moves[count - 1], depth, previousTarget);
    }
    for (const auto& probe : expected) {
        const auto score = history.Score(position, Move(probe.uci), Move(first), Move(second), previousTarget);
        if (score != probe.score) {
            std::fprintf(stderr, "%s %s expected %d got %d\n", fen, probe.uci, int(probe.score), int(score));
            std::exit(1);
        }
    }
}

// Scores produced by the pinned Rust search.rs methods. These fixtures do not
// collide in the compact table and apply to both capacities.
template<class History>
void CheckOriginalScoreVectors() {
    CheckScores<History>(START, "e7e5", 4, 1, {"d2d4", "e2e4"},
        {{"d2d4", -285}, {"e2e4", 285}, {"b1c3", 0}});
    CheckScores<History>(START, nullptr, 4, 1, {"d2d4", "e2e4"},
        {{"d2d4", -190}, {"e2e4", 190}});
    CheckScores<History>(START, "e7e5", 4, 24, {"d2d4", "e2e4"},
        {{"d2d4", -2787}, {"e2e4", 2787}, {"b1c3", 0}});
    CheckScores<History>(START, "e7e5", 4, 1, {"d2d4", "e2e4"},
        {{"d2d4", -285}, {"e2e4", std::numeric_limits<int32_t>::max() - 1},
         {"b1c3", std::numeric_limits<int32_t>::max()}}, "b1c3", "e2e4");
    CheckScores<History>("rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq - 0 1",
        "e2e4", 35, 1, {"d7d5", "g8f6"},
        {{"d7d5", -3069}, {"g8f6", 3069}, {"g8h6", 0}});
    CheckScores<History>("7k/8/2n1r3/1p3p2/3N4/8/8/K7 w - - 0 1", "h7h8", 3, 1,
        {"d4b5", "a1b1", "d4c6", "d4e6"},
        {{"d4b5", -272}, {"d4c6", 524016}, {"d4e6", 1574672}, {"d4f5", 768}, {"a1b1", 0}});
    CheckScores<History>("7k/8/8/3pP3/8/8/8/K7 w - d6 0 1", "d7d5", 3, 1,
        {"e5e6", "e5d6"}, {{"e5d6", 2064}, {"e5e6", 0}, {"a1b1", 0}});
    CheckScores<History>("7k/8/8/8/8/8/1r6/K7 w - - 0 1", nullptr, 5, 1, {},
        {{"a1b2", 1572864}});
    CheckScores<History>("1r4k1/P7/8/8/8/8/8/K7 w - - 0 1", "h8g8", 6, 1,
        {"a7a8n", "a7b8q", "a7a8q"},
        {{"a7a8q", 2097221}, {"a7a8r", 1572933}, {"a7a8b", 1048645},
         {"a7a8n", 524357}, {"a7b8q", 3671040}, {"a7b8n", 2098176}});
    // The mcu-max caller can encode a default queen promotion with zero.
    CheckScores<History>("1r4k1/P7/8/8/8/8/8/K7 w - - 0 1", nullptr, 4, 1, {},
        {{"a7a8q", std::numeric_limits<int32_t>::max()}, {"a7a8n", 524288}}, "a7a8");
}

void CheckPrefixAndReset() {
    const auto position = Position(START);
    const mcumax_position_move moves[] = {Move("d2d4"), Move("e2e4"), Move("b1c3")};
    CompactRustMoveHistory prefix;
    CompactRustMoveHistory streamed;
    prefix.UpdateCutoff(position, moves, 3, moves[1], 4);
    streamed.UpdateTried(position, moves[0], moves[1], 4);
    streamed.UpdateTried(position, moves[1], moves[1], 4);
    for (const auto move : moves) {
        Check(prefix.Score(position, move, INVALID_MOVE, INVALID_MOVE) ==
              streamed.Score(position, move, INVALID_MOVE, INVALID_MOVE), "inclusive cutoff prefix");
    }
    Check(prefix.Score(position, moves[2], INVALID_MOVE, INVALID_MOVE) == 0,
          "moves after cutoff receive no penalty");
    prefix.Clear();
    Check(prefix.Score(position, moves[1], INVALID_MOVE, INVALID_MOVE) == 0, "clear on new game");
}

void CheckReductions() {
    uint32_t digest = 2166136261U;
    for (int depth = 0; depth < 64; ++depth) {
        for (int played = 0; played < 64; ++played) {
            const auto value = RustLmrReduction(depth, played);
            const auto expected = depth == 0 ? 0 : static_cast<int>(
                std::log(depth) * std::log(played + 1) * 0.65 + 1.0);
            Check(value == expected, "individual LMR depth/played entry");
            digest = (digest ^ value) * 16777619U;
        }
    }
    // FNV-1a over upstream's generated 64x64 raw bytes, in row-major order.
    Check(digest == UINT32_C(0x8643a63b), "pinned Rust LMR table digest");
    Check(RustLmrReduction(70, 99) == 12 && RustLmrReduction(0, 80) == 0,
          "LMR indices clamp at table bounds");
}

} // namespace

int main() {
    CheckOriginalScoreVectors<CompactRustMoveHistory>();
    CheckOriginalScoreVectors<FullRustMoveHistory>();
    // These two legal opening moves share a compact butterfly slot.
    CheckScores<FullRustMoveHistory>(START, nullptr, 4, 1, {"h2h3"}, {{"e2e4", 0}});
    CheckScores<CompactRustMoveHistory>(START, nullptr, 4, 1, {"h2h3"}, {{"e2e4", 95}});
    CheckPrefixAndReset();
    CheckReductions();
    return 0;
}
