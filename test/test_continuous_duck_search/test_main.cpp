#include <algorithm>
#include <vector>
#include <cstdio>

#include "../../src/duck_chess_search_workspace.hpp"
#include "../../src/duck_rook_rank.hpp"
#include <cstdlib>

#include "litch_max/chess_notation.hpp"
#include "litch_max/chess_strings.hpp"
#include "litch_max/duck_chess_analysis.hpp"
#include "litch_max/initial_fen.hpp"

namespace {
using namespace litch_max;
void Check(bool okay, const char* message) {
    if (!okay) { std::printf("FAIL: %s\n", message); std::exit(1); }
}
uint8_t Square(const char* name) {
    uint8_t square = 64U;
    Check(TryParseUciSquare(name, square), "square parses");
    return square;
}
struct Observe {
    const char* fen;
    uint8_t duck;
    DuckChessSearchStats* stats;
    ThinkCandidate last{};
    ThinkCandidate completed{};
    uint32_t publications = 0U;
    uint32_t lastNodes = 0U;
    uint32_t completedNodes = 0U;
    uint8_t targetDepth = 1U;
    uint32_t extraNodes = 0U;
    static void Candidate(void* context, const ThinkCandidate& candidate) {
        auto& self = *static_cast<Observe*>(context);
        UciMove move;
        DuckChessMoveResult result;
        Check(candidate.isDuck && TryFormatUciMove(candidate.fromSquare, candidate.toSquare,
                  candidate.promotion, move) && TryApplyDuckMove(self.fen, self.duck, move.CStr(), result),
              "every published candidate is a real legal root move");
        Check(result.capturedKing == candidate.capturedKing, "terminal flag matches applied move");
        char piece = '\0';
        Check(candidate.capturedKing ? candidate.duckDestination == 255U :
                  candidate.duckDestination < 64U && candidate.duckDestination != self.duck &&
                  !TryGetFenPieceAtSquare(result.resultingFen.CStr(), candidate.duckDestination, piece),
              "published compound turn has legal relocation or terminal no-duck");
        self.last = candidate;
        self.lastNodes = self.stats->nodesVisited;
        ++self.publications;
        if (self.stats->completedDepth == self.targetDepth && self.completedNodes == 0U) {
            self.completed = candidate;
            self.completedNodes = self.stats->nodesVisited;
        }
    }
    static bool Stop(void* context) {
        const auto& self = *static_cast<Observe*>(context);
        return self.completedNodes != 0U && self.stats->nodesVisited >= self.completedNodes + self.extraNodes;
    }
};
struct CancelAfterCalls { uint32_t calls = 0U; uint32_t limit = 0U; };
bool CancelAfter(void* context) {
    auto& value = *static_cast<CancelAfterCalls*>(context);
    return ++value.calls >= value.limit;
}
bool Same(const ThinkCandidate& candidate, const DuckChessTurn& turn) {
    UciMove move;
    return TryFormatUciMove(candidate.fromSquare, candidate.toSquare, candidate.promotion, move) &&
           move.View() == turn.chessMove.View() && candidate.duckDestination == turn.duckDestination;
}
void TestInitialAndInterruptedDepth(DuckChessAnalysisWorkspace& workspace) {
    DuckChessSearchConfig config;
    config.continuousAnalysis = true;
    config.workspace = &workspace;
    config.maxNodes = 1U;
    DuckChessSearchStats stats;
    DuckChessTurn best;
    Observe observed{INITIAL_FEN, Square("a4"), &stats};
    config.candidateObserver = {&Observe::Candidate, &observed};
    // A complete Hint needs the whole root iteration; stopping at two nodes
    // must not publish a partial fallback.
    config.maxNodes = 2U;
    Check(!FindBestDuckChessTurn(INITIAL_FEN, observed.duck, config, best, stats),
          "incomplete initial scan has no Hint result");
    Check(observed.publications == 0U && stats.completedDepth == 0U &&
              best.chessMove.Empty(),
          "partial initial scan never publishes a compound Hint");
    config.maxNodes = 100000U;
    observed = Observe{INITIAL_FEN, Square("a4"), &stats};
    observed.extraNodes = 30U;
    Check(FindBestDuckChessTurn(INITIAL_FEN, observed.duck, config, best, stats, &Observe::Stop, &observed),
          "interruption during depth2 retains fallback");
    Check(stats.canceled && stats.completedDepth == 1U && observed.completedNodes > 0U &&
              stats.nodesVisited == observed.completedNodes + observed.extraNodes && Same(observed.completed, best),
          "unfinished deeper comparison cannot replace previous completed depth");
    std::printf("initial depth=%u nodes=%u scratch=%u\n", stats.completedDepth, stats.nodesVisited, stats.workspaceBytes);
    Check(stats.workspaceBytes == DuckChessAnalysisWorkspace::DuckRequiredBytes() && stats.workspaceBytes <= 24U * 1024U && !stats.depthLimitReached && !stats.allocationFailed,
          "Duck owns proportional bounded scratch only for its current search");
}
void TestPersistedInitialPositionWithCenterDuck(
    DuckChessAnalysisWorkspace& workspace) {
    DuckChessSearchConfig config;
    config.continuousAnalysis = true;
    config.workspace = &workspace;
    config.maxNodes = 10000U;
    DuckChessSearchStats stats;
    DuckChessTurn best;
    Observe observed{INITIAL_FEN, Square("d5"), &stats};
    config.candidateObserver = {&Observe::Candidate, &observed};
    Check(FindBestDuckChessTurn(INITIAL_FEN, observed.duck, config, best,
                                stats),
          "persisted initial position with d5 Duck completes its root");
    Check(observed.publications > 0U && stats.completedDepth != 0U &&
              Same(observed.last, best),
          "d5 Duck Hint is published only after a complete root iteration");
}
void TestGenuineDepth(DuckChessAnalysisWorkspace& workspace) {
    constexpr char FEN[] = "7k/8/8/8/8/8/8/K7 w - - 0 1";
    DuckChessSearchStats stats;
    DuckChessTurn best;
    Observe observed{FEN, Square("d4"), &stats};
    observed.targetDepth = 2U;
    observed.extraNodes = 17U;
    DuckChessSearchConfig config;
    config.continuousAnalysis = true;
    config.workspace = &workspace;
    config.maxNodes = 1000000U;
    config.candidateObserver = {&Observe::Candidate, &observed};
    Check(FindBestDuckChessTurn(FEN, observed.duck, config, best, stats, &Observe::Stop, &observed),
          "search progresses through genuinely deeper compound turns");
    Check(stats.completedDepth == 2U && stats.canceled && Same(observed.completed, best) &&
              stats.nodesVisited == observed.completedNodes + 17U,
          "depth3 interruption preserves completed depth2");
    std::printf("deeper depth=%u nodes=%u move=%s duck=%u\n", stats.completedDepth, stats.nodesVisited,
                best.chessMove.CStr(), best.duckDestination);
}
void TestTacticalReply(DuckChessAnalysisWorkspace& workspace) {
    constexpr char FEN[] = "3k4/8/5n2/3r4/8/8/8/3Q3K w - - 0 1";
    DuckChessSearchStats stats;
    DuckChessTurn best;
    Observe observed{FEN, Square("a4"), &stats};
    observed.targetDepth = 2U;
    DuckChessSearchConfig config;
    config.continuousAnalysis = true;
    config.workspace = &workspace;
    config.maxNodes = 1000000U;
    config.candidateObserver = {&Observe::Candidate, &observed};
    Check(FindBestDuckChessTurn(FEN, observed.duck, config, best, stats, &Observe::Stop, &observed),
          "tactical search returns real compound turn");
    Check(stats.completedDepth >= 2U, "tactical reply horizon completes");
    DuckChessMoveResult applied;
    Check(TryApplyDuckMove(FEN, observed.duck, best.chessMove.CStr(), applied), "tactical result applies");
    for (uint8_t from = 0U; from < 64U; ++from) {
        uint64_t destinations = 0ULL;
        Check(GetDuckLegalDestinationsMask(applied.resultingFen.CStr(), best.duckDestination, from, destinations),
              "tactical oracle enumerates opponent replies");
        for (uint8_t to = 0U; to < 64U; ++to) {
            char piece = '\0';
            Check((destinations & (1ULL << to)) == 0ULL ||
                      !TryGetFenPieceAtSquare(applied.resultingFen.CStr(), to, piece) || piece != 'Q',
                  "deeper best protects queen from poisoned rook capture");
        }
    }
    std::printf("tactical depth=%u nodes=%u move=%s duck=%u\n", stats.completedDepth,
                stats.nodesVisited, best.chessMove.CStr(), best.duckDestination);
}
void TestEveryPromotion(DuckChessAnalysisWorkspace& workspace) {
    // Three king moves and four a7-a8 promotions, each followed by sixty
    // different legal duck placements. A queen-only generator visits240
    // instead of420 compound turns and fails this boundary check.
    constexpr char FEN[] = "7k/P7/8/8/8/8/8/K7 w - - 0 1";
    DuckChessSearchStats stats;
    DuckChessTurn best;
    Observe observed{FEN, Square("d4"), &stats};
    DuckChessSearchConfig config;
    config.continuousAnalysis = true;
    config.workspace = &workspace;
    config.maxNodes = 10000U;
    config.candidateObserver = {&Observe::Candidate, &observed};
    Check(FindBestDuckChessTurn(FEN, observed.duck, config, best, stats, &Observe::Stop, &observed),
          "promotion position yields a completed root");
    Check(stats.completedDepth == 1U && stats.candidateTurns == 420U && stats.nodesVisited == 420U,
          "initial root covers all four promotions and all compound placements");
}
void TestPreferredCompoundCoverage() {
    using litch_max::duck_chess_search_internal::CompoundMove;
    using litch_max::duck_chess_search_internal::Frame;
    struct Case { const char* fen; uint8_t duck; CompoundMove preferred; };
    const Case cases[] = {
        {"7k/P7/8/8/8/8/8/K7 w - - 0 1", Square("d4"), {Square("a7"), Square("a8"), 'n', Square("d5")}},
        {"4k3/8/8/8/8/8/4Q3/4K3 w - - 0 1", Square("a4"), {Square("e2"), Square("e8"), '\0', 255U, true}},
        {"4k3/8/8/3pP3/8/8/8/4K3 w - d6 0 1", Square("a4"), {Square("e5"), Square("d6"), '\0', Square("e4")}},
        {"4kr2/8/8/8/8/8/8/R3K2R w KQ - 0 1", Square("a4"), {Square("e1"), Square("g1"), '\0', Square("d5")}},
    };
    const auto keys = [&](const Case& test, CompoundMove preference) {
        litch_max::duck_chess_rules_internal::DuckPosition root;
        Check(litch_max::duck_chess_rules_internal::ParseDuckPosition(test.fen, root), "coverage root parses");
        Frame frame;
        frame.Begin(root, test.duck, 1U, -1000001, 1000001, preference);
        std::vector<uint32_t> result;
        while (frame.Next()) {
            const auto& candidate = frame.candidate;
            UciMove move;
            DuckChessMoveResult applied;
            Check(TryFormatUciMove(candidate.from, candidate.to, candidate.promotion, move) &&
                  TryApplyDuckMove(test.fen, test.duck, move.CStr(), applied), "each streamed preferred/ordinary chess half uses production Duck legality");
            char occupied = '\0';
            Check(candidate.capturedKing == applied.capturedKing && (candidate.capturedKing ? candidate.duck == 255U :
                  candidate.duck < 64U && candidate.duck != test.duck &&
                  !TryGetFenPieceAtSquare(applied.resultingFen.CStr(), candidate.duck, occupied)), "every streamed tuple has a legal mandatory placement or terminal no-duck");
            const uint32_t promotion = candidate.promotion == 'q' ? 4U : candidate.promotion == 'r' ? 3U :
                candidate.promotion == 'b' ? 2U : candidate.promotion == 'n' ? 1U : 0U;
            result.push_back(candidate.from | (candidate.to << 6U) | (promotion << 12U) |
                             ((candidate.duck < 64U ? candidate.duck : 64U) << 15U));
        }
        std::sort(result.begin(), result.end());
        Check(std::adjacent_find(result.begin(), result.end()) == result.end(), "cached preferences never duplicate a compound choice");
        return result;
    };
    for (const auto& test : cases) {
        const auto full = keys(test, {});
        Check(keys(test, test.preferred) == full, "preferred promotion/king capture/EP/castle neither omits nor adds any compound choice");
        auto invalidPlacement = test.preferred;
        invalidPlacement.duck = test.duck;
        Check(keys(test, invalidPlacement) == full, "a different cached blocker is validated before emission and does not lose coverage");
    }
}

void TestEvaluationAcrossDuckPlacements(DuckChessAnalysisWorkspace& workspace) {
    struct Fixture {
        const char* fen;
        uint8_t duck;
        uint32_t seed;
        const char* move;
        uint8_t destination;
        int32_t score;
    };
    // Measured with the original scalar evaluator. En passant and an ordinary
    // rook capture change which pieces may attack each new blocker square.
    const Fixture fixtures[]{
        {"4k3/8/8/3pP3/8/8/8/K7 w - d6 0 2", Square("c4"), 99523U, "e5d6", Square("d7"), 977},
        {"r3k2r/8/8/8/8/8/8/R3K2R w KQkq - 0 1", Square("b1"), 127U, "h1h8", Square("a7"), 4481},
    };
    for (const auto& fixture : fixtures) {
        DuckChessSearchConfig config;
        config.workspace = &workspace;
        config.maxNodes = 8192U;
        config.maxDepth = 15U;
        config.rngSeed = fixture.seed;
        DuckChessTurn best;
        DuckChessSearchStats stats;
        Check(FindBestDuckChessTurn(fixture.fen, fixture.duck, config, best, stats) &&
              best.chessMove == fixture.move && best.duckDestination == fixture.destination &&
              best.score == fixture.score && stats.completedDepth == 2U && stats.nodesVisited == 8192U,
              "reused leaf material and occupancy match the original compound search");
    }
}

void TestTerminalAndFowled(DuckChessAnalysisWorkspace& workspace) {
    constexpr char FEN[] = "4k3/8/8/8/8/8/4Q3/4K3 w - - 0 1";
    DuckChessSearchStats stats;
    DuckChessTurn best;
    Observe observed{FEN, Square("a4"), &stats};
    DuckChessSearchConfig config;
    config.continuousAnalysis = true;
    config.workspace = &workspace;
    config.maxNodes = 1U;
    config.candidateObserver = {&Observe::Candidate, &observed};
    Check(FindBestDuckChessTurn(FEN, observed.duck, config, best, stats) && stats.completed &&
              best.capturedKing && best.duckDestination == 255U && observed.publications == 1U,
          "immediate king capture is published even at minimum budget");
    config.candidateObserver = {};
    config.maxNodes = 10000U;
    Check(!FindBestDuckChessTurn("8/8/8/8/8/8/8/7k w - - 0 1", Square("a4"), config, best, stats) && stats.completed,
          "fowled side has no invented move");
}

// Independent full-turn enumeration of the lone king's escapes. A move is
// safe if at least one mandatory fresh Duck placement leaves the opponent
// with a move and without an immediate king capture.
int EnumeratedEscapes(const duck_chess_rules_internal::DuckPosition& root, uint8_t duck, uint8_t king) {
    using namespace duck_chess_rules_internal;
    uint64_t moves = GenerateDestinations(root, duck, king);
    int count = 0;
    while (moves) {
        const auto to = static_cast<uint8_t>(__builtin_ctzll(moves));
        moves &= moves - 1U;
        ParsedUciMove move;
        move.fromSquare = king;
        move.toSquare = to;
        DuckPosition after = root;
        MoveCapture capture;
        Check(ApplyMove(after, duck, move, capture), "enumerated king step applies");
        if (LowerPiece(capture.piece) == 'k') { ++count; continue; }
        bool safe = false;
        for (uint8_t next = 0; next < 64 && !safe; ++next) {
            if (next == duck || after.board[next] != '\0') continue;
            bool opponentMove = false, kingCapture = false;
            for (uint8_t from = 0; from < 64; ++from) {
                const uint64_t destinations = GenerateDestinations(after, next, from);
                opponentMove |= destinations != 0;
                kingCapture |= (destinations & (1ULL << to)) != 0;
            }
            safe = opponentMove && !kingCapture;
        }
        if (safe) ++count;
    }
    return count;
}

void TestLoneKingGeometry() {
    using namespace duck_chess_rules_internal;
    struct Fixture { const char* fen; const char* king; };
    const Fixture fixtures[]{
        {"7k/8/8/8/8/8/4Q3/K7 b - - 0 1", "h8"},
        {"7K/8/8/8/8/8/4q3/k7 w - - 0 1", "h8"},
        {"7k/8/8/8/8/8/4R3/K7 b - - 0 1", "h8"},
        {"7K/8/8/8/8/8/4r3/k7 w - - 0 1", "h8"},
        {"7k/8/8/8/8/2K5/3RR3/8 b - - 0 1", "h8"},
        {"8/3rr3/2k5/8/8/8/8/K7 w - - 0 1", "a1"},
        {"7k/8/8/8/8/2K5/2BRR3/8 b - - 0 1", "h8"},
        {"8/2brr3/2k5/8/8/8/8/K7 w - - 0 1", "a1"},
        {"7k/8/8/8/8/2K5/2BR4/8 b - - 0 1", "h8"},
        {"8/2br4/2k5/8/8/8/8/K7 w - - 0 1", "a1"},
        {"7k/8/8/8/8/2K5/2B5/8 b - - 0 1", "h8"},
        {"8/2b5/2k5/8/8/8/8/K7 w - - 0 1", "a1"},
        {"8/8/8/8/8/2k5/1R6/KR6 b - - 0 1", "c3"},
        {"kr6/1r6/2K5/8/8/8/8/8 w - - 0 1", "c6"},
    };
    for (const auto& fixture : fixtures) {
        DuckPosition root;
        Check(ParseDuckPosition(fixture.fen, root), "bare king fixture parses");
        const auto king = Square(fixture.king);
        for (uint8_t duck = 0; duck < 64; ++duck) {
            if (!IsValidDuck(root, duck)) continue;
            const int actual = duck_chess_search_internal::CountSafeLoneKingEscapes(root, duck);
            Check(actual >= 0 && actual == EnumeratedEscapes(root, duck, king),
                  "cached escape geometry matches all legal complete turns");
        }
    }
}

void TestSingleRookMirrors(DuckChessAnalysisWorkspace& workspace) {
    DuckChessSearchConfig config;
    config.workspace = &workspace;
    config.maxDepth = 1U;
    config.maxNodes = 100000U;
    DuckChessSearchStats stats;
    DuckChessTurn a, b;
    Check(FindBestDuckChessTurn("7k/8/8/8/8/8/4R3/K7 w - - 0 1", Square("d4"), config, a, stats),
          "white rook conversion root completes");
    Check(FindBestDuckChessTurn("7k/3r4/8/8/8/8/8/K7 b - - 0 1", Square("e5"), config, b, stats),
          "black rook conversion mirror completes");
    Check(a.score == b.score && !a.capturedKing && !b.capturedKing,
          "single-rook conversion score mirrors across colors");
    ParsedUciMove aMove;
    Check(TryParseUciMove(a.chessMove.CStr(), aMove), "rook move parses");
    DuckChessMoveResult applied;
    Check(TryApplyDuckMove("7k/8/8/8/8/8/4R3/K7 w - - 0 1", Square("d4"), a.chessMove.CStr(), applied) &&
          a.duckDestination < 64U && a.duckDestination != Square("d4"),
          "rook conversion preserves complete-turn legality");
}

void TestRookConfinementComponents() {
    using namespace duck_chess_rules_internal;
    DuckPosition position;
    duck_chess_search_internal::RookConfinementMetrics unguarded, guarded;
    Check(ParseDuckPosition("7k/7R/8/8/8/8/8/K7 b - - 0 1", position) &&
          duck_chess_search_internal::InspectRookConfinement(position, Square("a4"), unguarded) &&
          !unguarded.rookSafe, "adjacent unprotected rook is marked unsafe");
    Check(ParseDuckPosition("7k/7R/6K1/8/8/8/8/8 b - - 0 1", position) &&
          duck_chess_search_internal::InspectRookConfinement(position, Square("a4"), guarded) &&
          guarded.rookSafe, "supporting king guards rook from the lone king");

    Check(ParseDuckPosition("7k/8/8/8/8/8/4R3/K7 b - - 0 1", position), "inward escape fixture parses");
    bool foundEqualEscapeDifferentInward = false;
    for (uint8_t a = 0; a < 64 && !foundEqualEscapeDifferentInward; ++a) {
        if (!IsValidDuck(position, a)) continue;
        duck_chess_search_internal::RookConfinementMetrics first;
        if (!duck_chess_search_internal::InspectRookConfinement(position, a, first)) continue;
        for (uint8_t b = static_cast<uint8_t>(a + 1U); b < 64; ++b) {
            if (!IsValidDuck(position, b)) continue;
            duck_chess_search_internal::RookConfinementMetrics second;
            if (!duck_chess_search_internal::InspectRookConfinement(position, b, second)) continue;
            if (first.escapes == second.escapes && first.inwardEscapes != second.inwardEscapes) {
                foundEqualEscapeDifferentInward = true;
                break;
            }
        }
    }
    Check(foundEqualEscapeDifferentInward, "inward confinement separates positions with equal total escapes");
    Check(ParseDuckPosition("7R/8/8/8/k7/8/8/K7 b - - 0 1", position), "edge king fixture parses");
    duck_chess_search_internal::RookConfinementMetrics edge;
    Check(duck_chess_search_internal::InspectRookConfinement(position, Square("d4"), edge) &&
          edge.inwardEscapes > 0U, "a-file king has legal steps toward center");
    Check(ParseDuckPosition("R7/8/8/8/3k4/8/8/7K b - - 0 1", position), "center king fixture parses");
    duck_chess_search_internal::RookConfinementMetrics center;
    Check(duck_chess_search_internal::InspectRookConfinement(position, Square("e5"), center) &&
          center.inwardEscapes == 0U, "central king has no inward steps");
}

void TestRookRankProof(DuckChessAnalysisWorkspace& workspace) {
    using namespace duck_chess_rules_internal;
    constexpr char FEN[] = "K4R2/6k1/8/8/8/8/8/8 w - - 0 1";
    constexpr uint8_t DUCK = 1U;
    DuckPosition root;
    Check(ParseDuckPosition(FEN, root), "rank fixture parses");
    const uint8_t rootRank = duck_chess_search_internal::RookWinRank(0U, 5U, 14U);
    Check(rootRank == 24U, "fixture has certified positive rank");
    DuckChessSearchConfig config;
    config.workspace = &workspace;
    config.difficulty = 11U;
    config.maxDepth = 1U;
    config.maxNodes = 200000U;
    DuckChessTurn result;
    DuckChessSearchStats stats;
    Check(FindBestDuckChessTurn(FEN, DUCK, config, result, stats) && stats.completed &&
          stats.completedDepth == 1U && !result.capturedKing && stats.nodesVisited > 1U,
          "complete root rank pass selects a nonterminal turn");
    DuckChessMoveResult moved;
    Check(TryApplyDuckMove(FEN, DUCK, result.chessMove.CStr(), moved), "rank-selected move applies");
    DuckPosition child;
    Check(ParseDuckPosition(moved.resultingFen.CStr(), child), "rank child parses");
    uint8_t attackingKing = 64U, rook = 64U;
    for (uint8_t s = 0; s < 64U; ++s) {
        if (child.board[s] == 'K') attackingKing = s;
        if (child.board[s] == 'R') rook = s;
    }
    const uint8_t loneKing = 14U;
    uint64_t replies = GenerateDestinations(child, result.duckDestination, loneKing);
    Check(replies != 0ULL, "selected proof does not fowl the defender");
    bool checkedReply = false;
    while (replies != 0ULL) {
        const uint8_t to = static_cast<uint8_t>(__builtin_ctzll(replies));
        replies &= replies - 1ULL;
        Check(to != attackingKing, "certified reply cannot capture attacking king");
        const uint8_t rank = to == rook ? 1U :
            duck_chess_search_internal::RookWinRank(attackingKing, rook, to);
        Check(rank != 0U && rank < rootRank, "every legal king reply descends strictly in rank");
        checkedReply = true;
    }
    Check(checkedReply, "at least one legal rank response checked");

    config.maxNodes = 200000U;
    CancelAfterCalls cancel{0U, 70U};
    Check(!FindBestDuckChessTurn(FEN, DUCK, config, result, stats, &CancelAfter, &cancel) &&
          stats.canceled && stats.completedDepth == 0U,
          "cancellation during rank pass publishes no partial turn");

    config.maxNodes = 4096U;
    DuckChessTurn strong, ordinary;
    DuckChessSearchStats strongStats, ordinaryStats;
    const bool strongHasMove = FindBestDuckChessTurn(FEN, DUCK, config, strong, strongStats);
    config.difficulty = 10U;
    const bool ordinaryHasMove = FindBestDuckChessTurn(FEN, DUCK, config, ordinary, ordinaryStats);
    Check(strongHasMove == ordinaryHasMove && strongStats.nodesVisited == ordinaryStats.nodesVisited &&
          (!strongHasMove || (strong.chessMove.View() == ordinary.chessMove.View() &&
                             strong.duckDestination == ordinary.duckDestination && strong.score == ordinary.score)),
          "low node cap falls back to unchanged search");
}

void TestSliderCaptureTransitions(DuckChessAnalysisWorkspace& workspace) {
    using namespace duck_chess_rules_internal;
    struct Fixture { const char* fen; const char* move; const char* king; SideToMove lone; };
    const Fixture fixtures[]{
        {"8/8/8/8/8/2k5/1R6/KRB5 b - - 0 1", "c3b2", "b2", SideToMove::Black},
        {"krb5/1r6/2K5/8/8/8/8/8 w - - 0 1", "c6b7", "b7", SideToMove::White},
        {"8/8/8/8/8/2k5/1R6/K1B5 b - - 0 1", "c3b2", "b2", SideToMove::Black},
        {"k1b5/1r6/2K5/8/8/8/8/8 w - - 0 1", "c6b7", "b7", SideToMove::White},
    };
    for (const auto& f : fixtures) {
        DuckPosition p;
        ParsedUciMove move;
        MoveCapture capture;
        const uint8_t duck = Square("h4");
        Check(ParseDuckPosition(f.fen, p) && TryParseUciMove(f.move, move) &&
              ApplyMove(p, duck, move, capture) && LowerPiece(capture.piece) == 'r',
              "rook capture applies in slider transition");
        p.sideToMove = f.lone;
        Check(duck_chess_search_internal::CountSafeLoneKingEscapes(p, duck) ==
              EnumeratedEscapes(p, duck, Square(f.king)), "slider descendant agrees with full turns");
    }
    DuckPosition bare;
    Check(ParseDuckPosition("7k/8/8/8/8/2K5/8/8 w - - 0 1", bare) &&
          duck_chess_search_internal::CountSafeLoneKingEscapes(bare, Square("d4")) == -1,
          "bare kings do not inherit slider pressure");
    DuckChessSearchConfig config;
    config.workspace = &workspace;
    config.maxDepth = 1;
    config.maxNodes = 100000;
    DuckChessTurn turn;
    DuckChessSearchStats stats;
    Check(FindBestDuckChessTurn("7k/8/8/8/8/2K5/2B5/8 w - - 0 1", Square("d4"), config, turn, stats) &&
          !turn.capturedKing && turn.score < duck_chess_search_internal::WIN - 1,
          "bishop pressure alone is not a terminal win");
    const char* hanging = "8/8/8/8/8/2k5/1R6/5B1K w - - 0 1";
    DuckChessMoveResult applied;
    Check(FindBestDuckChessTurn(hanging, Square("d4"), config, turn, stats) &&
          TryApplyDuckMove(hanging, Square("d4"), turn.chessMove.CStr(), applied),
          "material protection search completes");
    DuckPosition after;
    Check(ParseDuckPosition(applied.resultingFen.CStr(), after), "material protection result parses");
    uint8_t rook = 64;
    for (uint8_t s = 0; s < 64; ++s) if (after.board[s] == 'R') rook = s;
    Check(rook < 64 && (GenerateDestinations(after, turn.duckDestination, Square("c3")) & (1ULL << rook)) == 0,
          "a hollow threat does not leave the rook capturable");
}

// Reconstruct the depth-one leaf for the Q versus K switch fixture from
// legal destinations and exhaustive king escapes, independently of search.
int QueenFixtureLeaf(const duck_chess_rules_internal::DuckPosition& p, uint8_t duck) {
    using namespace duck_chess_rules_internal;
    uint8_t kings[2]{64, 64};
    int material = 0;
    for (uint8_t s = 0; s < 64; ++s) {
        if (p.board[s] == 'K') kings[0] = s;
        if (p.board[s] == 'k') kings[1] = s;
        if (p.board[s] == 'Q') material += 900;
        if (p.board[s] == 'q') material -= 900;
    }
    Check(kings[0] < 64 && kings[1] < 64, "queen fixture retains both kings");
    const unsigned side = static_cast<unsigned>(p.sideToMove);
    auto analyze = [&](DuckPosition pos, int& moves, int& capture, bool& kingCapture) {
        for (uint8_t from = 0; from < 64; ++from) {
            uint64_t dest = GenerateDestinations(pos, duck, from);
            moves += __builtin_popcountll(dest);
            while (dest) {
                const auto to = static_cast<uint8_t>(__builtin_ctzll(dest));
                dest &= dest - 1U;
                if (to == kings[1U - static_cast<unsigned>(pos.sideToMove)]) kingCapture = true;
                if (LowerPiece(pos.board[to]) == 'q') capture = 900;
            }
        }
    };
    int currentMoves = 0, currentCapture = 0, otherMoves = 0, otherCapture = 0;
    bool currentKing = false, otherKing = false;
    analyze(p, currentMoves, currentCapture, currentKing);
    if (!currentMoves || currentKing) return duck_chess_search_internal::WIN;
    const int escapes = EnumeratedEscapes(p, duck, kings[side]);
    if (!escapes) return -duck_chess_search_internal::WIN + 1;
    auto other = p;
    other.sideToMove = side == 0 ? SideToMove::Black : SideToMove::White;
    analyze(other, otherMoves, otherCapture, otherKing);
    const uint8_t king = kings[side];
    const int row = king / 8, col = king % 8;
    const int edge = std::min(std::min(row, 7-row), std::min(col, 7-col));
    const int corner = std::min(row, 7-row) + std::min(col, 7-col);
    const int dr = row - kings[1U-side] / 8, df = col - kings[1U-side] % 8;
    const int distance = std::max(dr < 0 ? -dr : dr, df < 0 ? -df : df);
    const int pressure = 140*(3-edge) + 40*(6-corner) + 90*(8-escapes) +
                         45*(7-distance) - (distance == 1 ? 600 : 0);
    return (side == 0 ? material : -material)*10 + currentMoves*3 - otherMoves*4 +
        currentCapture - otherCapture*2 - (otherKing ? 180 : 0) - pressure;
}

void TestEndgameRepeatPreference(DuckChessAnalysisWorkspace& workspace) {
    const char* fen = "7k/8/8/8/8/8/4Q3/K7 w - - 0 1";
    const uint8_t duck = Square("d4");
    DuckChessSearchConfig config;
    config.workspace = &workspace;
    config.maxDepth = 1;
    config.maxNodes = 100000U;
    DuckChessSearchStats stats;
    DuckChessTurn original, preferred, fresh;
    Check(FindBestDuckChessTurn(fen, duck, config, original, stats) && stats.completedDepth == 1,
          "endgame reference completes");
    ParsedUciMove move;
    Check(TryParseUciMove(original.chessMove.CStr(), move), "reference move parses");
    config.duckRepeatedFrom = move.fromSquare;
    config.duckRepeatedTo = move.toSquare;
    Check(FindBestDuckChessTurn(fen, duck, config, preferred, stats) && stats.completedDepth == 1 &&
          preferred.score <= original.score && preferred.score >= original.score - 100,
          "repeat preference keeps a bounded raw score");
    config.duckRepeatedFrom = config.duckRepeatedTo = 64;
    Check(FindBestDuckChessTurn(fen, duck, config, fresh, stats) && fresh.score == original.score &&
          fresh.chessMove.View() == original.chessMove.View() && fresh.duckDestination == original.duckDestination,
          "omitting history restores deterministic baseline");
    Check(FindBestDuckChessTurn(INITIAL_FEN, duck, config, original, stats), "ordinary reference completes");
    Check(TryParseUciMove(original.chessMove.CStr(), move), "ordinary move parses");
    config.duckRepeatedFrom = move.fromSquare;
    config.duckRepeatedTo = move.toSquare;
    Check(FindBestDuckChessTurn(INITIAL_FEN, duck, config, preferred, stats) &&
          preferred.score == original.score && preferred.chessMove.View() == original.chessMove.View() &&
          preferred.duckDestination == original.duckDestination, "history leaves non-endgame roots unchanged");
    const char* captureFen = "4k3/8/8/8/8/8/4Q3/4K3 w - - 0 1";
    Check(TryParseUciMove("e2e8", move), "capture parses");
    config.duckRepeatedFrom = move.fromSquare;
    config.duckRepeatedTo = move.toSquare;
    Check(FindBestDuckChessTurn(captureFen, duck, config, preferred, stats) && preferred.capturedKing &&
          preferred.score == duck_chess_search_internal::WIN, "history cannot demote a king capture");

    using namespace duck_chess_rules_internal;
    const char* switchFen = "7k/8/8/8/8/8/4Q3/K7 w - - 0 1";
    const uint8_t switchDuck = Square("a8");
    config.duckRepeatedFrom = config.duckRepeatedTo = 64;
    Check(FindBestDuckChessTurn(switchFen, switchDuck, config, original, stats) &&
          TryParseUciMove(original.chessMove.CStr(), move), "switch reference completes");
    config.duckRepeatedFrom = move.fromSquare;
    config.duckRepeatedTo = move.toSquare;
    Check(FindBestDuckChessTurn(switchFen, switchDuck, config, preferred, stats), "switch search completes");
    ParsedUciMove selected;
    Check(TryParseUciMove(preferred.chessMove.CStr(), selected) &&
          (selected.fromSquare != move.fromSquare || selected.toSquare != move.toSquare),
          "history changes the selected chess move");
    DuckPosition after;
    MoveCapture capture;
    Check(ParseDuckPosition(switchFen, after) && ApplyMove(after, switchDuck, selected, capture),
          "selected move applies");
    const int rawLeaf = -QueenFixtureLeaf(after, preferred.duckDestination);
    std::printf("switch %s@%u %d -> %s@%u %d raw=%d\n", original.chessMove.CStr(), original.duckDestination,
                original.score, preferred.chessMove.CStr(), preferred.duckDestination, preferred.score, rawLeaf);
    Check(preferred.score <= original.score && preferred.score >= original.score - 100 &&
          preferred.score == rawLeaf,
          "published score is the raw selected leaf score");
}
} // namespace
int main() {
    DuckChessAnalysisWorkspace workspace;
    TestInitialAndInterruptedDepth(workspace);
    TestPersistedInitialPositionWithCenterDuck(workspace);
    TestGenuineDepth(workspace);
    TestTacticalReply(workspace);
    TestEveryPromotion(workspace);
    TestPreferredCompoundCoverage();
    TestEvaluationAcrossDuckPlacements(workspace);
    TestTerminalAndFowled(workspace);
    TestLoneKingGeometry();
    TestSingleRookMirrors(workspace);
    TestRookConfinementComponents();
    TestRookRankProof(workspace);
    TestSliderCaptureTransitions(workspace);
    TestEndgameRepeatPreference(workspace);
    std::puts("continuous Duck production search passed");
    return 0;
}
