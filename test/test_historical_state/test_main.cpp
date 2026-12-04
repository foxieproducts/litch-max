// Historical failure families, exercised at the engine state boundary.
// These are constructed adversarial cases, not undisclosed historical FENs.
// Rule authority: https://handbook.fide.com/chapter/e012023 (3.7, 3.8, 9.2)
// Duck differences: https://duckchess.com/ (king capture, no check, blocker).
// One exact source case: https://github.com/lichess-org/lila/issues/7009.
#include <cstdio>
#include <cstring>
#include <string>

#include "litch_max/classic_game.hpp"
#include "litch_max/classic_chess_search.hpp"
#include "litch_max/duck_chess_rules.hpp"
#include "../../src/classic_chess_repetition.hpp"

namespace {
using namespace litch_max;
using namespace litch_max::classic_chess::internal;
unsigned failures = 0, cases = 0, assertions = 0;
const char* active = "setup";

struct Case {
    unsigned before = failures;
    explicit Case(const char* id) { active = id; ++cases; }
    ~Case() {
        std::printf("[HISTORICAL_CASE] {\"id\":\"%s\",\"status\":\"%s\"}\n",
                    active, failures == before ? "passed" : "failed");
    }
};
void Check(bool value, const char* label) {
    ++assertions;
    if (!value) { ++failures; std::printf("[FAIL] %s: %s\n", active, label); }
}
uint8_t Square88(const char* text) {
    return static_cast<uint8_t>(('8' - text[1]) * 16 + text[0] - 'a');
}
uint8_t Square64(const char* text) {
    return static_cast<uint8_t>(('8' - text[1]) * 8 + text[0] - 'a');
}
ClassicMove Move(const char* text) {
    uint8_t promotion = 0;
    if (std::strlen(text) == 5) {
        switch (text[4]) {
            case 'q': promotion = MCUMAX_QUEEN; break;
            case 'r': promotion = MCUMAX_ROOK; break;
            case 'b': promotion = MCUMAX_BISHOP; break;
            case 'n': promotion = MCUMAX_KNIGHT; break;
        }
    }
    return {Square88(text), Square88(text + 2), promotion};
}
ClassicPosition Load(const char* fen) {
    ClassicGame game;
    game.Reset();
    Check(game.SetFen(fen), "fixture admitted by production facade");
    ClassicPosition result{};
    Check(game.Import(result), "fixture imports to playable Classic position");
    return result;
}
bool Same(const ClassicPosition& left, const ClassicPosition& right) {
    return std::memcmp(&left, &right, sizeof(left)) == 0;
}

void SpecialMoveRoundtrips() {
    struct Fixture { const char* id; const char* fen; const char* move; };
    const Fixture fixtures[] = {
        {"HSTATE-ROUNDTRIP-CASTLE-WK", "r3k2r/8/8/8/8/8/8/R3K2R w KQkq - 0 1", "e1g1"},
        {"HSTATE-ROUNDTRIP-CASTLE-WQ", "r3k2r/8/8/8/8/8/8/R3K2R w KQkq - 0 1", "e1c1"},
        {"HSTATE-ROUNDTRIP-CASTLE-BK", "r3k2r/8/8/8/8/8/8/R3K2R b KQkq - 0 1", "e8g8"},
        {"HSTATE-ROUNDTRIP-CASTLE-BQ", "r3k2r/8/8/8/8/8/8/R3K2R b KQkq - 0 1", "e8c8"},
        {"HSTATE-ROUNDTRIP-EP-W", "4k3/8/8/3pP3/8/8/8/4K3 w - d6 0 1", "e5d6"},
        {"HSTATE-ROUNDTRIP-EP-B", "4k3/8/8/8/3Pp3/8/8/4K3 b - d3 0 1", "e4d3"},
        {"HSTATE-ROUNDTRIP-PROMOTE-Q", "1r5k/P7/8/8/8/8/8/7K w - - 0 1", "a7b8q"},
        {"HSTATE-ROUNDTRIP-PROMOTE-R", "1r5k/P7/8/8/8/8/8/7K w - - 0 1", "a7b8r"},
        {"HSTATE-ROUNDTRIP-PROMOTE-B", "1r5k/P7/8/8/8/8/8/7K w - - 0 1", "a7b8b"},
        {"HSTATE-ROUNDTRIP-PROMOTE-N", "1r5k/P7/8/8/8/8/8/7K w - - 0 1", "a7b8n"},
    };
    for (const auto& fixture : fixtures) {
        Case test(fixture.id);
        auto position = Load(fixture.fen);
        const auto before = position;
        const auto singleton = mcumax;
        const auto identity = ComputeRepetitionIdentity(position);
        const auto publicKey = classic_chess::PositionKey(position);
        mcumax_position_undo undo{};
        if (!mcumax_position_make(&position, Move(fixture.move), &undo)) {
            Check(false, "special move applies"); continue;
        }
        const auto incremental = AdvanceRepetitionIdentity(identity, position, undo);
        const auto complete = ComputeRepetitionIdentity(position);
        Check(incremental.key == complete.key && incremental.auxiliary == complete.auxiliary,
              "special move delta equals complete repetition identity");
        mcumax_position_unmake(&position, &undo);
        Check(Same(position, before), "unmake restores every byte of parent state");
        Check(ComputeRepetitionIdentity(position).key == identity.key &&
                  classic_chess::PositionKey(position) == publicKey,
              "unmake restores both public and search identities");
        Check(std::memcmp(&singleton, &mcumax, sizeof(singleton)) == 0,
              "pure state traversal does not mutate retained game");
    }
}

void IdentityPairs() {
    struct Fixture { const char* id; const char* left; const char* right; bool equal; };
    const Fixture fixtures[] = {
        {"HSTATE-IDENTITY-EP-LEGAL", "4k3/8/8/3pP3/8/8/8/4K3 w - d6 0 1", "4k3/8/8/3pP3/8/8/8/4K3 w - - 0 1", false},
        {"HSTATE-IDENTITY-EP-HORIZONTAL-PIN", "8/8/8/r4pPK/8/8/8/4k3 w - f6 0 1", "8/8/8/r4pPK/8/8/8/4k3 w - - 0 1", true},
        {"HSTATE-IDENTITY-EP-FILE-PIN", "4r1k1/8/8/3pP3/8/8/8/4K3 w - d6 0 1", "4r1k1/8/8/3pP3/8/8/8/4K3 w - - 0 1", true},
        {"HSTATE-IDENTITY-EP-NO-CAPTURER", "4k3/8/8/3p4/8/8/8/4K3 w - d6 0 1", "4k3/8/8/3p4/8/8/8/4K3 w - - 0 1", true},
        {"HSTATE-IDENTITY-CASTLING-RIGHT", "4k3/8/8/8/8/8/8/R3K2R w KQ - 0 1", "4k3/8/8/8/8/8/8/R3K2R w K - 0 1", false},
        {"HSTATE-IDENTITY-COUNTERS", "4k3/8/8/8/8/8/8/R3K2R w KQ - 0 1", "4k3/8/8/8/8/8/8/R3K2R w KQ - 99 42", true},
    };
    for (const auto& fixture : fixtures) {
        Case test(fixture.id);
        auto left = Load(fixture.left), right = Load(fixture.right);
        const auto leftBefore = left, rightBefore = right;
        Check((classic_chess::PositionKey(left) == classic_chess::PositionKey(right)) == fixture.equal,
              "public position identity obeys legal EP and historical castling rights");
        Check((ComputeRepetitionIdentity(left).key == ComputeRepetitionIdentity(right).key) == fixture.equal,
              "search identity agrees independently on equivalence");
        Check(Same(left, leftBefore) && Same(right, rightBefore), "identity queries are pure");
    }
}

void ReplacementRook() {
    struct Fixture { const char* id; const char* fen; const char* moves[5]; const char* expected; const char* castle; };
    const Fixture fixtures[] = {
        {"HSTATE-REPLACEMENT-ROOK-W", "4k3/8/8/8/8/8/1b4R1/R3K2R b KQ - 0 1",
         {"b2a1", "g2a2", "a1b2", "a2a1", "b2d4"}, "4k3/8/8/8/3b4/8/8/R3K2R w K - 0 1", "e1c1"},
        {"HSTATE-REPLACEMENT-ROOK-B", "r3k2r/1B4r1/8/8/8/8/8/4K3 w kq - 0 1",
         {"b7a8", "g7a7", "a8b7", "a7a8", "b7d5"}, "r3k2r/8/8/3B4/8/8/8/4K3 b k - 0 1", "e8c8"},
    };
    for (const auto& fixture : fixtures) {
        Case test(fixture.id);
        auto position = Load(fixture.fen);
        const auto before = position;
        mcumax_position_undo undos[5]{};
        unsigned applied = 0;
        for (const char* move : fixture.moves) {
            if (!mcumax_position_make(&position, Move(move), &undos[applied])) {
                Check(false, "capture/replacement sequence applies"); break;
            }
            ++applied;
        }
        auto expected = Load(fixture.expected);
        Check(applied == 5 && classic_chess::PositionKey(position) == classic_chess::PositionKey(expected),
              "replacement rook never regains captured original rook right");
        Check(!mcumax_position_is_check(&position, position.side), "rejection is not a check artifact");
        const auto replacement = position;
        mcumax_position_undo ignored{};
        Check(!mcumax_position_make(&position, Move(fixture.castle), &ignored) && Same(position, replacement),
              "attempted castle with replacement rook rejects without state mutation");
        while (applied) mcumax_position_unmake(&position, &undos[--applied]);
        Check(Same(position, before), "undo across capture and replacement restores original rights");
    }
}

void CustomStartRepetition() {
    // Exact initial FEN and moves from lila #7009; this tests engine identity,
    // not the server/UI claim workflow reported there.
    Case test("HSTATE-LILA-7009-IDENTITY");
    auto position = Load("4k3/8/8/8/8/4P3/8/4K3 w - - 0 1");
    RepetitionPath<16> path;
    path.Reset(position);
    const char* moves[] = {"e1d2", "e8d7", "d2e1", "d7e8", "e1f2", "e8f7", "f2e1", "f7e8"};
    const auto start = ComputeRepetitionIdentity(position);
    for (unsigned ply = 0; ply < 8; ++ply) {
        mcumax_position_undo undo{};
        if (!mcumax_position_make(&position, Move(moves[ply]), &undo)) {
            Check(false, "historical repetition sequence applies"); break;
        }
        path.MadeChild(position, undo, ply);
        Check(path.Repeated(ply + 1, 0) == (ply == 7), "third occurrence includes custom initial position");
    }
    Check(ComputeRepetitionIdentity(position).key == start.key, "historical final position equals initial identity");
}

void DuckPromotionCapture() {
    for (const char suffix : {'q', 'r', 'b', 'n'}) {
        for (const bool black : {false, true}) {
            std::string id = "HSTATE-DUCK-PROMOTION-KING-CAPTURE-";
            id += black ? 'B' : 'W'; id += '-'; id += suffix;
            Case test(id.c_str());
            const char* fen = black ? "7k/8/8/8/8/8/p7/1K6 b - - 99 12" : "1k6/P7/8/8/8/8/8/7K w - - 99 12";
            std::string move = black ? "a2b1" : "a7b8"; move += suffix;
            DuckChessMoveResult result;
            Check(TryApplyDuckMove(fen, Square64("d4"), move.c_str(), result), "capture promotion applies");
            Check(result.capturedKing && result.capturedPieceValid && result.captureSquareValid &&
                      result.captureSquare == Square64(black ? "b1" : "b8"),
                  "promotion and terminal king-capture metadata coexist");
            std::string expected = black ? "7k/8/8/8/8/8/8/1" : "1";
            expected += black ? suffix : static_cast<char>(suffix - 'a' + 'A');
            expected += black ? "6 w - - 0 13" : "6/8/8/8/8/8/8/7K b - - 0 12";
            Check(result.resultingFen.View() == expected, "promotion resets halfmove and increments only black fullmove");
            Check(!TryApplyDuckMove(fen, Square64(black ? "b1" : "b8"), move.c_str(), result),
                  "occupied duck input rejects capture promotion");
            Check(!result.capturedKing && !result.capturedPieceValid && !result.captureSquareValid &&
                      result.resultingFen.Empty(), "rejected operation clears stale terminal result");
        }
    }
}
} // namespace

int main() {
    SpecialMoveRoundtrips();
    IdentityPairs();
    ReplacementRook();
    CustomStartRepetition();
    DuckPromotionCapture();
    std::printf("[HISTORICAL_STATE] cases=%u assertions=%u failures=%u\n", cases, assertions, failures);
    return failures ? 1 : 0;
}
