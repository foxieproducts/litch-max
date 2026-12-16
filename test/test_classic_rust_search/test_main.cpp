#include "litch_max/classic_chess_kpk.hpp"
#include "litch_max/classic_chess_search.hpp"
#include "litch_max/classic_repetition_history.hpp"
#include "litch_max/initial_fen.hpp"
#include "../../src/classic_chess_fen.hpp"
#include "../../src/classic_chess_repetition.hpp"
#include "../support/allocation_probe.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
using namespace litch_max;
using namespace litch_max::classic_chess;
using Move = mcumax_position_move;

void Check(bool ok, const char* message) {
    if (!ok) {
        std::fprintf(stderr, "Rust search: %s\n", message);
        std::exit(1);
    }
}

mcumax_position Position(const char* fen) {
    mcumax_struct game{};
    mcumax_position position{};
    Check(internal::TryParseFen(fen, game) && mcumax_position_import(&position, &game), fen);
    return position;
}

uint8_t Square(const char* text) {
    return static_cast<uint8_t>(('8' - text[1]) * 16 + text[0] - 'a');
}

uint8_t Promotion(char symbol) {
    switch (symbol) {
        case 'q': return MCUMAX_QUEEN;
        case 'r': return MCUMAX_ROOK;
        case 'b': return MCUMAX_BISHOP;
        case 'n': return MCUMAX_KNIGHT;
        default: return 0;
    }
}

Move Uci(const char* text) { return {Square(text), Square(text + 2), Promotion(text[4])}; }

Move MoveOf(const ThinkCandidate& c) {
    const auto square = [](uint8_t n) { return static_cast<uint8_t>((n / 8U) * 16U + n % 8U); };
    return {square(c.fromSquare), square(c.toSquare), Promotion(c.promotion)};
}

bool Same(Move a, Move b) {
    return a.from == b.from && a.to == b.to && a.promotion == b.promotion;
}

SearchConfig Config(unsigned depth) {
    SearchConfig config;
    config.algorithm = SearchAlgorithm::Esp32RustChess;
    config.evaluationBackend = EvaluationBackend::Nnue;
    config.majorPieceConversion = true;
    config.maxDepth = static_cast<uint8_t>(depth);
    config.reversibleHalfmoves = 0;
    return config;
}

struct Observation {
    const mcumax_position* caller = nullptr;
    uint32_t nodes = 0, progress = 0, stopAt = UINT32_MAX;
    unsigned roots = 0, publications = 0, preliminaries = 0, full = 0;
    unsigned minimumDepth = 0;
    uint8_t previousDepth = 0;
    bool cancelAfterFirstFull = false;
    bool cancelDuringQuietScan = false;
    unsigned firstNodePolls = 0;
    ThinkCandidate latest{};

    static void Cooperate(void* data, uint32_t node) {
        auto& s = *static_cast<Observation*>(data);
        Check(node == ++s.nodes, "cooperation covers every node across both search stages");
    }
    static void Progress(void* data, uint32_t node) {
        auto& s = *static_cast<Observation*>(data);
        Check(node >= s.progress && node <= s.nodes, "progress reports cumulative actual nodes");
        s.progress = node;
    }
    static bool Stop(void* data) {
        auto& s = *static_cast<Observation*>(data);
        if (s.cancelDuringQuietScan && s.nodes == 1 && ++s.firstNodePolls >= 2) return true;
        return s.nodes >= s.stopAt;
    }
    static void Root(void* data, const ThinkCandidate& candidate) {
        auto& s = *static_cast<Observation*>(data);
        ++s.roots;
        Check(candidate.IsAvailable() && !candidate.isDuck && !candidate.replayed &&
              candidate.source == ThinkCandidateSource::Search && candidate.scoreValid &&
              candidate.scoreUnits == ThinkScoreUnits::ClassicPawn100 &&
              candidate.completedNodes == s.nodes && candidate.completedNodes >= s.latest.completedNodes &&
              candidate.scorePerspective == (s.caller->side == MCUMAX_BOARD_WHITE ? SideToMove::White : SideToMove::Black),
              "completed roots identify the search, score, mover, and actual work");
        auto copy = *s.caller;
        mcumax_position_undo undo{};
        Check(mcumax_position_make(&copy, MoveOf(candidate), &undo) && !mcumax_position_is_check(&copy, s.caller->side),
              "published move passes strict real rules and king safety");
        mcumax_position_unmake(&copy, &undo);
        Check(std::memcmp(&copy, s.caller, sizeof(copy)) == 0, "published move unmake restores root");
        if (candidate.rootKind == ThinkRootKind::ClassicPreliminary) {
            Check(s.roots == 1 && candidate.completedDepth <= 2, "one preliminary root precedes Full");
            ++s.preliminaries;
        } else {
            Check(candidate.rootKind == ThinkRootKind::ClassicFull && candidate.completedDepth > s.previousDepth,
                  "only a genuinely deeper complete Full root publishes");
            s.previousDepth = candidate.completedDepth;
            ++s.full;
            if (s.cancelAfterFirstFull && s.full == 1) s.stopAt = s.nodes + 3;
        }
    }
    static void Publish(void* data, const ThinkCandidate& candidate) {
        auto& s = *static_cast<Observation*>(data);
        Check(candidate.completedDepth >= s.minimumDepth, "publications honor the Hint depth floor");
        ++s.publications;
        s.latest = candidate;
    }
};

SearchResult Run(SearchWorkspace& work, const mcumax_position& root, SearchConfig config, Observation& seen) {
    const auto before = root;
    const auto singleton = mcumax;
    seen.caller = &root;
    seen.minimumDepth = config.minimumDepth;
    config.cooperate = Observation::Cooperate;
    config.cooperateContext = &seen;
    config.shouldStop = Observation::Stop;
    config.stopContext = &seen;
    config.progressObserver = {Observation::Progress, &seen};
    config.candidateObserver = {Observation::Publish, &seen, Observation::Root};
    const auto allocations = search_allocation_probe::calls;
    const auto result = work.Run(root, config);
    Check(search_allocation_probe::calls == allocations && result.allocationFailureBytes == 0, "search uses no heap");
    Check(std::memcmp(&root, &before, sizeof(root)) == 0 && std::memcmp(&mcumax, &singleton, sizeof(mcumax)) == 0,
          "run leaves the caller root and the legacy singleton intact");
    Check(seen.nodes == result.nodes && seen.progress == result.nodes, "final node count agrees with hooks");
    Check(result.stackLimitedNodes <= result.horizonNodes && result.horizonNodes <= result.nodes,
          "stack-limited static leaves are counted exactly within the reported work");
    if (config.maxNodes)
        Check(result.nodes <= std::max<uint32_t>(config.maxNodes, config.firstRootNodeReserve), "hard node cap");
    Check(result.available == (seen.publications > 0), "availability agrees with eligible publications");
    if (result.available) {
        Check(Same(result.move, MoveOf(seen.latest)) && result.score == seen.latest.score &&
              result.completedDepth == seen.latest.completedDepth &&
              result.preliminaryOnly == (seen.latest.rootKind == ThinkRootKind::ClassicPreliminary),
              "return retains the last completed eligible root across interruption");
    } else {
        Check(result.move.from == MCUMAX_SQUARE_INVALID, "unavailable search exposes no move");
    }
    return result;
}

SearchResult Run(SearchWorkspace& work, const mcumax_position& root, SearchConfig config) {
    Observation seen;
    return Run(work, root, config, seen);
}

void CheckUpstreamTactics(SearchWorkspace& work) {
    // Original Rust engine 86d351b, 320 slots, check_interval=1. The mate
    // and loose-queen fixtures come from crates/chess-engine/tests/search.rs.
    struct Case { const char* fen; const char* move; unsigned depth; int raw, score; };
    const Case cases[] = {
        {"6k1/5ppp/8/8/8/8/5PPP/R5K1 w - - 0 1", "a1a8", 3, 1774, 29999},
        {"r5k1/5ppp/8/8/8/8/5PPP/6K1 b - - 0 1", "a8a1", 3, 1774, 29999},
        {"4k3/8/8/3q4/8/4N3/8/4K3 w - - 0 1", "e3d5", 4, -745, 0},
        {"4k3/8/4n3/8/3Q4/8/8/4K3 b - - 0 1", "e6d4", 4, -745, 0},
        {"8/k1P5/2K5/8/8/8/8/8 w - - 0 1", "c7c8r", 2, 350, 2700},
    };
    for (const auto& test : cases) {
        const auto root = Position(test.fen);
        Check(Evaluate(root, EvaluationBackend::Nnue) == test.raw, "original Rust side-relative NNUE score");
        const auto result = Run(work, root, Config(test.depth));
        Check(result.available && !result.interrupted && Same(result.move, Uci(test.move)) &&
              result.score == test.score, test.fen);
    }
}

uint64_t Perft(mcumax_position& position, unsigned depth) {
    if (depth == 0) return 1;
    const auto parent = position;
    uint64_t nodes = 0;
    mcumax_position_iterator iterator{};
    mcumax_position_iterator_init(&iterator);
    Move move{};
    while (mcumax_position_iterator_next(&position, &iterator, &move)) {
        mcumax_position_undo undo{};
        if (!mcumax_position_make_generated(&position, move, &undo)) continue;
        nodes += Perft(position, depth - 1);
        mcumax_position_unmake(&position, &undo);
        Check(std::memcmp(&position, &parent, sizeof(parent)) == 0, "perft make/unmake restores every parent");
    }
    return nodes;
}

void CheckRulesAndPriority(SearchWorkspace& work) {
    struct Case { const char* fen; uint64_t perft3; const char* bad; };
    const Case cases[] = {
        {"8/8/8/r4pPK/8/8/8/4k3 w - f6 0 1", 316, "g5f6"},
        {"r3k2r/8/8/8/2b5/8/8/R3K2R w KQkq - 0 1", 16883, "e1g1"},
        {"1r5k/P7/8/8/8/8/8/7K w - - 0 1", 1034, "a7c8q"},
        {"r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1", 97862, "e1e8"},
    };
    for (const auto& test : cases) {
        auto root = Position(test.fen);
        auto config = Config(3);
        config.rootPreferred = Uci(test.bad);
        auto copy = root;
        mcumax_position_undo undo{};
        Check(!mcumax_position_make(&copy, config.rootPreferred, &undo), "preferred move fixture is genuinely illegal");
        Check(Perft(root, 3) == test.perft3, "pinned EP, castling, promotion and Kiwipete perft");
        const auto result = Run(work, root, config);
        Check(result.available && !Same(result.move, config.rootPreferred), "illegal priority cannot bypass generated legal moves");
    }
    struct Terminal { const char* fen; int score; uint16_t clock; };
    const Terminal endpoints[] = {
        {"7k/6Q1/6K1/8/8/8/8/8 b - - 100 1", -30000, 100},
        {"7k/5Q2/6K1/8/8/8/8/8 b - - 0 1", 0, 0},
        {"7k/8/8/8/8/8/2N5/K7 w - - 0 1", 0, 0},
        {"4k3/8/8/8/8/8/8/R3K3 w - - 100 1", 0, 100},
    };
    for (const auto& test : endpoints) {
        for (bool preliminary : {false, true}) {
            auto config = Config(3);
            config.reversibleHalfmoves = test.clock;
            config.preliminaryRoot = preliminary;
            config.rootPreferred = Uci("a1a8");
            const auto result = Run(work, Position(test.fen), config);
            Check(result.terminal && !result.available && !result.interrupted && result.score == test.score, test.fen);
        }
    }
    auto config = Config(2);
    config.reversibleHalfmoves = 99;
    const auto mate = Run(work, Position("6k1/5ppp/8/8/8/8/5PPP/R5K1 w - - 99 1"), config);
    Check(mate.available && mate.score == 29999 && Same(mate.move, Uci("a1a8")), "mate on 100th halfmove has priority");
    config.reversibleHalfmoves = 0;
    const auto drawn = Position("k7/8/PK6/8/8/8/8/8 w - - 0 1");
    const auto won = Position("4k3/8/4K3/4P3/8/8/8/8 w - - 0 1");
    Check(TryProbeKpk(drawn, 0).outcome == KpkOutcome::Draw && TryProbeKpk(won, 0).outcome == KpkOutcome::PawnWin,
          "fixture outcomes come from the product KPK bitbase");
    const auto draw = Run(work, drawn, config), win = Run(work, won, config);
    Check(draw.available && draw.score == 0 && win.available && win.score > 0 && win.score < 29500,
          "KPK leaves retain exact draw knowledge and a winning non-mate score");
}

void CheckHistory(SearchWorkspace& work) {
    constexpr const char* cycleFen = "4k1n1/8/8/8/8/8/8/4K1N1 w - - 0 1";
    const auto root = Position(cycleFen);
    auto board = root;
    internal::RepetitionPath<16> path;
    path.Reset(board);
    std::array<mcumax_position_undo, 8> undo{};
    const Move cycle[]{Uci("g1f3"), Uci("g8f6"), Uci("f3g1"), Uci("f6g8")};
    for (uint8_t ply = 0; ply < 8; ++ply) {
        Check(mcumax_position_make(&board, cycle[ply % 4], &undo[ply]), "legal knight cycle");
        path.MadeChild(board, undo[ply], ply);
        Check(path.Repeated(ply + 1, 0) == (ply == 7), "requires three matching real positions");
    }
    Check(!path.Repeated(8, 1), "a hypothetical pass cannot count a pre-null repetition");
    board.side ^= MCUMAX_BOARD_WHITE | MCUMAX_BOARD_BLACK;
    path.MadeNullChild(board, 8);
    Check(path.Key(9) != path.Key(8) && !path.Repeated(9, 9), "hypothetical side has its own key and path");
    board.side ^= MCUMAX_BOARD_WHITE | MCUMAX_BOARD_BLACK;
    for (auto i = undo.size(); i > 0; --i) mcumax_position_unmake(&board, &undo[i - 1]);
    Check(std::memcmp(&root, &board, sizeof(root)) == 0, "null and every real move unwind");
    auto config = Config(8);
    RepetitionHistory prefix;
    Check(prefix.TryAddFen(cycleFen), "Rust pre-root history accepts exact position key");
    config.repetitionHistory = &prefix;
    auto combined = Position(cycleFen);
    internal::RepetitionPath<16> combinedPath;
    combinedPath.Reset(combined);
    for (uint8_t ply = 0; ply < 4; ++ply) {
        mcumax_position_undo edge{};
        Check(mcumax_position_make(&combined, cycle[ply], &edge), "single cycle reaches prior root");
        combinedPath.MadeChild(combined, edge, ply);
    }
    Check(combinedPath.Repeated(4, 0, &prefix) && !combinedPath.Repeated(4, 1, &prefix),
          "Rust repetition combines history at real root and excludes hypothetical null prefix");
    const auto twofoldRoot = Run(work, root, config);
    Check(!twofoldRoot.terminal && twofoldRoot.available,
          "one historical occurrence alone is not adjudicated as a draw");
    Check(prefix.Size() == 1U, "single historical occurrence remains a twofold position");
    Check(prefix.TryAddFen(cycleFen), "second historical root occurrence appends");
    const auto thirdRoot = Run(work, root, config);
    Check(thirdRoot.terminal && thirdRoot.score == 0 && !thirdRoot.available,
          "Rust recognizes the third occurrence at root");
    constexpr const char* mateFen = "7k/6Q1/6K1/8/8/8/8/8 b - - 0 1";
    RepetitionHistory mateHistory;
    Check(mateHistory.TryAddFen(mateFen) && mateHistory.TryAddFen(mateFen),
          "Rust mate fixture has valid repetition identities");
    config.repetitionHistory = &mateHistory;
    const auto mateRoot = Run(work, Position(mateFen), config);
    Check(mateRoot.terminal && mateRoot.score < 0,
          "Rust checkmate takes priority over a third-occurrence draw");
    config.repetitionHistory = nullptr;
    config = Config(8);
    config.maxDepth = 5U;
    config.reversibleHalfmoves = 20U;
    const auto orderedWithoutHistory = Run(work, root, config);
    RepetitionHistory irrelevant;
    uint64_t irrelevantKey = 0U;
    Check(TryRepetitionKey("7k/8/8/8/8/8/8/K7 w - - 0 1", irrelevantKey) &&
          irrelevant.AddKey(irrelevantKey), "unreachable history key is valid but unrelated to search roots");
    config.repetitionHistory = &irrelevant;
    const auto orderedWithHistory = Run(work, root, config);
    Check(orderedWithoutHistory.available && orderedWithHistory.available &&
          Same(orderedWithoutHistory.move, orderedWithHistory.move) &&
          orderedWithoutHistory.score == orderedWithHistory.score &&
          orderedWithoutHistory.completedDepth == orderedWithHistory.completedDepth &&
          orderedWithoutHistory.nodes == orderedWithHistory.nodes &&
          orderedWithHistory.cacheOrderHits == orderedWithoutHistory.cacheOrderHits &&
          orderedWithHistory.cacheOrderHits > 0U,
          "irrelevant pre-root history preserves Rust TT move ordering and matched search work");
    config.repetitionHistory = nullptr;
    config = Config(8);
    const auto cached = Run(work, root, config);
    Check(cached.cacheOrderHits > 0 && cached.reversibleBoundRefusals > 0 && cached.cacheCutoffs == 0,
          "reversible nonzero-clock paths retain ordering while refusing history-dependent cutoffs");
    config.cacheMode = CacheMode::Disabled;
    const auto uncached = Run(work, root, config);
    Check(uncached.cacheOrderHits == 0 && uncached.cacheCutoffs == 0, "disabled TT supplies no moves or bounds");
    config = Config(4);
    const auto fresh = Position(INITIAL_FEN);
    const auto enabled = Run(work, fresh, config);
    Check(enabled.cacheCutoffs > 0 && enabled.scoutSearches > 0, "zeroing entries and PVS are exercised");
    config.nullMovePruning = false;
    const auto noNull = Run(work, fresh, config);
    Check(noNull.nodes != enabled.nodes && noNull.completedDepth == enabled.completedDepth,
          "the verified null-move branch does work and preserves the caller board");
}

void CheckBudgets(SearchWorkspace& work) {
    const auto root = Position(INITIAL_FEN);
    auto config = Config(20);
    config.maxNodes = 1;
    const auto tiny = Run(work, root, config);
    Check(tiny.nodes == 1 && tiny.interrupted && !tiny.available, "one node cannot publish a partial root");
    config.preliminaryRoot = true;
    const auto strictPre = Run(work, root, config);
    Check(strictPre.nodes == 1 && strictPre.interrupted && !strictPre.available, "preliminary also obeys the strict cap");
    config.firstRootNodeReserve = 4096;
    Observation first;
    const auto reserved = Run(work, root, config, first);
    Check(reserved.interrupted && reserved.available && reserved.preliminaryOnly && reserved.nodes > config.maxNodes &&
          first.preliminaries == 1 && first.full == 0, "explicit first-root reserve stops at one reply-aware preliminary");
    config.firstRootNodeReserve = 0;
    config.maxNodes = 6000;
    Observation normal;
    const auto budget = Run(work, root, config, normal);
    Check(budget.interrupted && budget.nodes == config.maxNodes && normal.preliminaries == 1 && normal.full > 0,
          "one cumulative cap across preliminary, aspiration retries, and Full search");
    Observation early;
    early.stopAt = 0;
    const auto canceled = Run(work, root, config, early);
    Check(canceled.interrupted && canceled.nodes == 0 && early.roots == 0, "cancellation before the first node");
    Observation live;
    live.cancelAfterFirstFull = true;
    const auto partial = Run(work, root, config, live);
    Check(partial.interrupted && live.preliminaries == 1 && live.full == 1 && partial.nodes >= live.stopAt &&
          partial.nodes <= live.stopAt + 63, "mid-iteration cancellation preserves its completed Full result");
    config.preliminaryRoot = false;
    config.maxDepth = 2;
    config.minimumDepth = 3;
    Observation withheld;
    const auto tooShallow = Run(work, root, config, withheld);
    Check(withheld.full == 2 && withheld.publications == 0 && !tooShallow.available, "ineligible roots stay diagnostic");
    config = Config(3);
    SearchWorkspace other;
    const auto reused = Run(work, root, config), fresh = Run(other, root, config);
    Check(Same(reused.move, fresh.move) && reused.nodes == fresh.nodes && reused.score == fresh.score &&
          reused.completedDepth == fresh.completedDepth, "cancellation and previous tables cannot contaminate a new request");
}

void CheckMateThreatPolicy(SearchWorkspace& work) {
    auto config = Config(16);
    config.mateThreatExtension = true;
    config.preliminaryRoot = true;
    config.firstRootNodeReserve = 4096;
    // A quiet rook move permits a forced mate in four after the enemy
    // queen's nonchecking threat. Both defenses avoid mate in four under
    // exhaustive legal replies. Also test the color-reversed board.
    struct Case { const char* fen; const char* defense; const char* alternative; };
    const Case cases[] = {
        {"r1b2rk1/ppp2ppp/8/1NbBp3/2QnPn2/8/PPPP1PqP/1RB1K2R w K - 0 12", "c4f1", "b5d4"},
        {"1rb1k2r/pppp1pQp/8/2qNpN2/1nBbP3/8/PPP2PPP/R1B2RK1 b k - 0 12", "c5f8", "b4d5"},
    };
    for (const auto& test : cases) {
        for (const uint16_t clock : {uint16_t{0}, uint16_t{UINT16_MAX}}) {
            config.reversibleHalfmoves = clock;
            for (const uint32_t cap : {225000U, 300000U}) {
                config.maxNodes = cap;
                const auto result = Run(work, Position(test.fen), config);
                Check(result.available && result.nodes == cap && !result.preliminaryOnly &&
                      (Same(result.move, Uci(test.defense)) || Same(result.move, Uci(test.alternative))),
                      "both sides avoid the proven mate on a known or imported clock at either budget");
            }
        }
    }
    // On an unrelated bare back-rank position, a hypothetical ...Ra1#
    // really is mate. A legal defense must leave the opponent no mate in one.
    auto board = Position("r5k1/5ppp/8/8/8/8/5PPP/6K1 w - - 0 1");
    auto passed = board;
    passed.side = MCUMAX_BOARD_BLACK;
    mcumax_position_undo undo{};
    Check(mcumax_position_make(&passed, Uci("a8a1"), &undo) &&
          mcumax_position_is_check(&passed, passed.side) && !mcumax_position_any_legal(&passed),
          "the separate rook fixture has an actual back-rank threat");
    config.maxNodes = 8192;
    const auto defense = Run(work, board, config);
    Check(defense.available && mcumax_position_make(&board, defense.move, &undo),
          "the rook defense is legal");
    mcumax_position_iterator iterator;
    mcumax_position_iterator_init(&iterator);
    Move reply{};
    while (mcumax_position_iterator_next(&board, &iterator, &reply)) {
        if (!mcumax_position_make_generated(&board, reply, &undo)) continue;
        Check(!mcumax_position_is_check(&board, board.side) || mcumax_position_any_legal(&board),
              "the back rank remains defensible against every legal reply");
        mcumax_position_unmake(&board, &undo);
    }
    // The opening position has 20 enemy pseudo moves and no checking move.
    // Cancellation must be observed during that scan, before any child work.
    config.preliminaryRoot = false;
    config.firstRootNodeReserve = 0;
    Observation canceled;
    canceled.cancelDuringQuietScan = true;
    const auto stopped = Run(work, Position(INITIAL_FEN), config, canceled);
    Check(stopped.interrupted && stopped.nodes == 1 && !stopped.available && !canceled.roots &&
          canceled.firstNodePolls == 2, "quiet mate-threat scans cannot wait for the 64-node stop poll");
}

void CheckProductionStackGuard(SearchWorkspace& work) {
    // Kiwipete has real check and recapture continuations long enough to
    // exercise the production stack allowance at ordinary fixed node caps.
    const auto root = Position("r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1");
    auto config = Config(31);
    config.maxNodes = 256;
    const auto early = Run(work, root, config);
    Check(early.interrupted && early.stackLimitedNodes == 0 && early.horizonNodes > 0,
          "ordinary early quiescence leaves do not claim a stack limit");
    config.maxNodes = 16384;
    const auto guarded = Run(work, root, config);
    Check(guarded.available && guarded.interrupted && guarded.stackLimitedNodes > 0 &&
          guarded.stackLimitedNodes < guarded.horizonNodes && guarded.completedDepth > early.completedDepth,
          "the production guard is reached in real search and retained roots have completed");

    Observation canceled;
    canceled.stopAt = guarded.nodes + 1;
    config.maxNodes = 65536;
    const auto stopped = Run(work, root, config, canceled);
    Check(stopped.interrupted && stopped.available && stopped.stackLimitedNodes >= guarded.stackLimitedNodes &&
          stopped.nodes >= canceled.stopAt && stopped.nodes <= canceled.stopAt + 63 &&
          stopped.completedDepth >= guarded.completedDepth,
          "cancellation after guarded work retains the completed root and exact work counters");
    SearchWorkspace independent;
    const auto clean = Position(INITIAL_FEN);
    const auto reused = Run(work, clean, Config(3)), fresh = Run(independent, clean, Config(3));
    Check(reused.score == fresh.score && Same(reused.move, fresh.move) && reused.nodes == fresh.nodes &&
          reused.horizonNodes == fresh.horizonNodes && reused.stackLimitedNodes == fresh.stackLimitedNodes,
          "stack-limited and canceled subtrees cannot contaminate another request");
}

void CheckShadowStackBoundary(SearchWorkspace& work) {
    // The isolated 736-byte build leaves exactly one quiescence frame at
    // the horizon of depth one. Every legal nonterminal child that is not
    // drawn therefore reaches the production stack-limit adjudication.
    auto config = Config(12);
    const auto rook = Position("4k3/8/8/8/8/8/8/R3K3 w - - 0 1");
    const auto quiet = Run(work, rook, config);
    Check(quiet.available && !quiet.interrupted && quiet.completedDepth == 1 &&
          quiet.horizonNodes > 0 && quiet.stackLimitedNodes == quiet.horizonNodes,
          "shadow advertises only the permitted full depth and counts every static leaf");
    config.reversibleHalfmoves = 99;
    const auto clock = Run(work, rook, config);
    Check(clock.available && clock.score == 0 && clock.horizonNodes == 0 && clock.stackLimitedNodes == 0,
          "a quiet 100th halfmove is an actual draw before static evaluation at the boundary");

    const auto mating = Position("7k/5Q2/6K1/8/8/8/8/8 w - - 99 1");
    const auto mate = Run(work, mating, config);
    auto after = mating;
    mcumax_position_undo undo{};
    Check(mate.available && mate.score == 29999 && mate.stackLimitedNodes == 0 &&
          mcumax_position_make(&after, mate.move, &undo) && mcumax_position_is_check(&after, after.side) &&
          !mcumax_position_any_legal(&after),
          "checkmate at the exact constrained horizon takes priority over clock and static evaluation");

    config.reversibleHalfmoves = 0;
    config.rootPreferred = Uci("c7c8q");
    const auto pawn = Position("8/k1P5/2K5/8/8/8/8/8 w - - 0 1");
    after = pawn;
    Check(mcumax_position_make(&after, config.rootPreferred, &undo) && !mcumax_position_is_check(&after, after.side) &&
          !mcumax_position_any_legal(&after), "the preferred queen promotion genuinely stalemates");
    const auto promotion = Run(work, pawn, config);
    Check(promotion.available && Same(promotion.move, Uci("c7c8r")) &&
          promotion.score > 0 && promotion.stackLimitedNodes > 0,
          "the boundary rejects queen stalemate in favor of a winning rook underpromotion");

    config = Config(4);
    // 96 legal root moves let the stop callback run at node 64, while the
    // first full root is still traversing these guarded child leaves.
    const auto wide = Position("1Q6/3Q1K2/k4Bp1/8/7Q/5B2/3R1R2/8 w - - 0 1");
    Observation first;
    first.stopAt = 64;
    const auto cut = Run(work, wide, config, first);
    Check(cut.interrupted && cut.nodes == first.stopAt && cut.stackLimitedNodes > 0 &&
          !cut.available && first.roots == 0, "cancellation during a constrained root publishes no partial move");
    SearchWorkspace independent;
    config.maxNodes = 2;
    const auto bounded = Run(work, rook, config), fresh = Run(independent, rook, config);
    Check(bounded.interrupted && bounded.stackLimitedNodes == 1 && bounded.horizonNodes == 1 &&
          !bounded.available && bounded.nodes == 2 && fresh.stackLimitedNodes == bounded.stackLimitedNodes &&
          fresh.horizonNodes == bounded.horizonNodes, "one constrained child exactly exhausts a two-node budget after reuse");
}
}

int main() {
    mcumax_init();
    SearchWorkspace workspace;
    Check(SearchWorkspace::RustSearchRequiredBytes() > 0 && SearchWorkspace::RustSearchRequiredBytes() <= sizeof(workspace),
          "Rust search fits the unchanged caller-owned reservation");
#if defined(LITCH_MAX_TEST_RUST_RECURSION_BYTES)
    static_assert(LITCH_MAX_TEST_RUST_RECURSION_BYTES == 736);
    constexpr bool shadow = true;
#else
    constexpr bool shadow = false;
#endif
    if (shadow) {
        CheckShadowStackBoundary(workspace);
    } else {
        CheckUpstreamTactics(workspace);
        CheckRulesAndPriority(workspace);
        CheckHistory(workspace);
        CheckMateThreatPolicy(workspace);
        CheckBudgets(workspace);
        CheckProductionStackGuard(workspace);
    }
    std::puts("Rust search tests passed");
}
