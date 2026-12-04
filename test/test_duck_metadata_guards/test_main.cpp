// Constructed invalid-position cases inspired by historical EP/rights defects.
// Duck lifts check restrictions, not pawn geometry or a piece's ownership:
// https://duckchess.com/ and FIDE Laws 3.1, 3.7.3.1, 3.8.2.
// These deliberately exercise the permissive setup-FEN API. They do not claim
// that normal legal play can produce this inconsistent historical metadata.
#include <cstdio>
#include <cstring>

#include "litch_max/duck_chess_rules.hpp"

namespace {
unsigned failures = 0, cases = 0;
uint8_t Square(const char* text) {
    return static_cast<uint8_t>(('8' - text[1]) * 8 + text[0] - 'a');
}
struct Fixture { const char* id; const char* fen; const char* move; };
void Reject(const Fixture& fixture) {
    ++cases;
    uint64_t mask = 0;
    const auto from = Square(fixture.move), to = Square(fixture.move + 2);
    const bool query = litch_max::GetDuckLegalDestinationsMask(fixture.fen, Square("a6"), from, mask);
    litch_max::DuckChessMoveResult result;
    const bool applied = litch_max::TryApplyDuckMove(fixture.fen, Square("a6"), fixture.move, result);
    // A stricter future parser may reject the entire malformed position. It
    // must never offer or apply the illegal move under either contract.
    const bool pass = (!query || !(mask & (1ULL << to))) && !applied &&
        !result.capturedPieceValid && !result.capturedKing && result.resultingFen.Empty();
    if (!pass) {
        ++failures;
        std::printf("[FAIL] %s query=%u advertised=%u applied=%u resulting_fen=%s\n", fixture.id,
                    unsigned(query), unsigned((mask >> to) & 1), unsigned(applied), result.resultingFen.CStr());
    }
    std::printf("[HISTORICAL_CASE] {\"id\":\"%s\",\"status\":\"%s\"}\n",
                fixture.id, pass ? "passed" : "failed");
}
void OrdinaryCapture(const Fixture& fixture, const char* expectedFen, char captured) {
    ++cases;
    litch_max::DuckChessMoveResult result;
    const bool pass = litch_max::TryApplyDuckMove(fixture.fen, Square("a6"), fixture.move, result) &&
        result.capturedPieceValid && result.capturedPieceFen == captured &&
        result.captureSquareValid && result.captureSquare == Square(fixture.move + 2) &&
        std::strcmp(result.resultingFen.CStr(), expectedFen) == 0;
    if (!pass) ++failures;
    std::printf("[HISTORICAL_CASE] {\"id\":\"%s\",\"status\":\"%s\"}\n",
                fixture.id, pass ? "passed" : "failed");
}
} // namespace

int main() {
    const Fixture fixtures[] = {
        {"HSTATE-DUCK-EP-OWN-TARGET-W", "4k3/8/3N4/3pP3/8/8/8/4K3 w - d6 0 1", "e5d6"},
        {"HSTATE-DUCK-EP-OWN-TARGET-B", "4k3/8/8/8/3Pp3/3n4/8/4K3 b - d3 0 1", "e4d3"},
        {"HSTATE-DUCK-EP-WRONG-RANK-W", "4k3/8/8/8/3pP3/8/8/4K3 w - d5 0 1", "e4d5"},
        {"HSTATE-DUCK-EP-WRONG-RANK-B", "4k3/8/8/3Pp3/8/8/8/4K3 b - d4 0 1", "e5d4"},
        {"HSTATE-DUCK-CASTLE-WRONG-SIDE-WK", "4K2R/8/8/8/8/8/8/4k3 w k - 0 1", "e8g8"},
        {"HSTATE-DUCK-CASTLE-WRONG-SIDE-WQ", "R3K3/8/8/8/8/8/8/4k3 w q - 0 1", "e8c8"},
        {"HSTATE-DUCK-CASTLE-WRONG-SIDE-BK", "4K3/8/8/8/8/8/8/4k2r b K - 0 1", "e1g1"},
        {"HSTATE-DUCK-CASTLE-WRONG-SIDE-BQ", "4K3/8/8/8/8/8/8/r3k3 b Q - 0 1", "e1c1"},
    };
    for (const auto& fixture : fixtures) Reject(fixture);
    // In permissive setup positions an occupied enemy target is an ordinary
    // capture. The off-destination pawn must survive, even if EP names it.
    OrdinaryCapture({"HSTATE-DUCK-EP-OCCUPIED-ENEMY-W", "4k3/8/3n4/3pP3/8/8/8/4K3 w - d6 0 1", "e5d6"},
                    "4k3/8/3P4/3p4/8/8/8/4K3 b - - 0 1", 'n');
    OrdinaryCapture({"HSTATE-DUCK-EP-OCCUPIED-ENEMY-B", "4k3/8/8/8/3Pp3/3N4/8/4K3 b - d3 0 1", "e4d3"},
                    "4k3/8/8/8/3P4/3p4/8/4K3 w - - 0 2", 'N');
    std::printf("[DUCK_METADATA_GUARDS] cases=%u failures=%u\n", cases, failures);
    return failures ? 1 : 0;
}
