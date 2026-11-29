#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

#include "litch_max/classic_chess_search.hpp"
#include "litch_max/duck_chess_search.hpp"
#include "litch_max/initial_fen.hpp"
#include "../../src/classic_chess_fen.hpp"
#include "../../src/classic_chess_incremental_evaluation.hpp"
#include "../support/allocation_probe.hpp"

namespace {
using namespace litch_max;
using namespace litch_max::classic_chess;
using namespace litch_max::classic_chess::internal;

void Check(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "[NNUE_INCREMENTAL] %s\n", message);
        std::exit(1);
    }
}

mcumax_position Position(const char* fen) {
    mcumax_struct snapshot{};
    mcumax_position position{};
    Check(TryParseFen(fen, snapshot) && mcumax_position_import(&position, &snapshot), fen);
    return position;
}

struct Coverage {
    unsigned edges = 0;
    unsigned castles[2]{}, enPassant[2]{}, promotions[2][2]{};

    void Record(const mcumax_position& parent, mcumax_position_move move) {
        ++edges;
        const unsigned side = parent.side == MCUMAX_BOARD_WHITE ? 0U : 1U;
        const auto type = parent.board[move.from] & 7U;
        if (type == MCUMAX_KING && std::abs(move.to - move.from) == 2)
            castles[side] |= move.to > move.from ? 1U : 2U;
        if (type < 3 && move.to == parent.en_passant && parent.board[move.to] == 0)
            ++enPassant[side];
        if (move.promotion != 0)
            promotions[side][parent.board[move.to] != 0] |= 1U << move.promotion;
    }
};

void CheckAccumulator(const mcumax_position& position, const NnueAccumulator& incremental,
                      const EvaluationState& selected) {
    NnueAccumulator fresh;
    fresh.Reset(position);
    Check(std::memcmp(fresh.lanes, incremental.lanes, sizeof(fresh.lanes)) == 0,
          "all 256 lanes match full refresh");
    Check(fresh.pieceCount == incremental.pieceCount, "piece count and bucket match full refresh");
    Check(selected.Evaluate(position) == fresh.Evaluate(position.side),
          "search lifecycle evaluates the selected accumulator for the current turn");
}

unsigned Walk(mcumax_position& position, NnueAccumulator& accumulator, EvaluationState& selected,
              Coverage& coverage, unsigned depth) {
    if (depth == 0) return 1;
    const auto parent = position;
    mcumax_position_iterator iterator{};
    mcumax_position_iterator_init(&iterator);
    mcumax_position_move move{};
    unsigned leaves = 0;
    while (mcumax_position_iterator_next(&position, &iterator, &move)) {
        mcumax_position_undo undo{};
        if (!mcumax_position_make_generated(&position, move, &undo)) continue;
        coverage.Record(parent, move);
        UpdateNnue(accumulator, position, undo, MoveDirection::Make);
        selected.MadeChild(position, undo);
        CheckAccumulator(position, accumulator, selected);
        leaves += Walk(position, accumulator, selected, coverage, depth - 1);
        selected.UnmakingChild(position, undo);
        UpdateNnue(accumulator, position, undo, MoveDirection::Unmake);
        mcumax_position_unmake(&position, &undo);
        Check(std::memcmp(&position, &parent, sizeof(parent)) == 0, "exact parent board after undo");
        CheckAccumulator(position, accumulator, selected);
    }
    return leaves;
}

void CheckMoves() {
    struct Fixture { const char* fen; unsigned depth, expectedLeaves; };
    constexpr Fixture fixtures[] = {
        {INITIAL_FEN, 3, 8902},
        {"r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1", 2, 2039},
        {"r3k2r/8/8/8/8/8/8/R3K2R b KQkq - 0 1", 2, 0},
        {"1r2k3/P7/8/8/8/8/7p/4K1R1 w - - 0 1", 2, 0},
        {"1r2k3/P7/8/8/8/8/7p/4K1R1 b - - 0 1", 2, 0},
        {"4k3/8/8/3pP3/8/8/8/4K3 w - d6 0 30", 2, 0},
        {"4k3/8/8/8/3Pp3/8/8/4K3 b - d3 0 30", 2, 0},
    };
    Coverage coverage;
    for (const auto& fixture : fixtures) {
        auto root = Position(fixture.fen);
        NnueAccumulator accumulator;
        accumulator.Reset(root);
        EvaluationState selected;
        selected.Reset(root, EvaluationBackend::Nnue);
        const unsigned leaves = Walk(root, accumulator, selected, coverage, fixture.depth);
        Check(fixture.expectedLeaves == 0 || leaves == fixture.expectedLeaves, "legal reference perft");
        // Search null moves change the side and EP marker only. The same
        // accumulators must also support real descendants of the null child.
        root.side ^= 24U;
        root.en_passant = MCUMAX_SQUARE_INVALID;
        CheckAccumulator(root, accumulator, selected);
        Walk(root, accumulator, selected, coverage, 1);
    }
    constexpr unsigned allPromotions = (1U << MCUMAX_KNIGHT) | (1U << MCUMAX_BISHOP) |
        (1U << MCUMAX_ROOK) | (1U << MCUMAX_QUEEN);
    for (unsigned side = 0; side < 2; ++side) {
        Check(coverage.castles[side] == 3 && coverage.enPassant[side] > 0, "castling and EP coverage");
        for (auto seen : coverage.promotions[side])
            Check(seen == allPromotions, "every promotion type with and without capture");
    }
    std::printf("[NNUE_INCREMENTAL] %u make/unmake pairs\n", coverage.edges);
}

void CheckSeed(SearchWorkspace& workspace, mcumax_position root, EvaluationBackend backend) {
    // Separate full-refresh oracle for the Seed move, score, and stable ties.
    mcumax_position_iterator iterator{};
    mcumax_position_iterator_init(&iterator);
    mcumax_position_move move{}, best{};
    int bestScore = std::numeric_limits<int>::min();
    while (mcumax_position_iterator_next(&root, &iterator, &move)) {
        mcumax_position_undo undo{};
        if (!mcumax_position_make_generated(&root, move, &undo)) continue;
        const int score = -Evaluate(root, backend);
        mcumax_position_unmake(&root, &undo);
        if (score > bestScore) { best = move; bestScore = score; }
    }
    ThinkCandidate seed, owned;
    Check(FindImmediateCandidate(root, seed, backend) &&
          workspace.FindImmediateCandidate(root, owned, backend), "both Seed entry points return legal moves");
    for (const auto& candidate : {seed, owned}) {
        Check(candidate.fromSquare == (best.from >> 4) * 8 + (best.from & 7) &&
              candidate.toSquare == (best.to >> 4) * 8 + (best.to & 7) &&
              candidate.score == bestScore && candidate.scoreValid, "Seed uses selected full-refresh score");
        Check(candidate.rootKind == ThinkRootKind::Seed && candidate.source == ThinkCandidateSource::Seed &&
              candidate.completedDepth == 0 && candidate.scoreUnits == ThinkScoreUnits::ClassicPawn100 &&
              candidate.scorePerspective == SideToMove::White, "Seed provenance and root score perspective");
    }
}

void CheckSearch() {
    auto root = Position(INITIAL_FEN);
    const auto saved = root;
    SearchWorkspace workspace;
    const auto allocationCount = search_allocation_probe::calls;
    for (const auto backend : {EvaluationBackend::Nnue, EvaluationBackend::Handcrafted, EvaluationBackend::Nnue}) {
        CheckSeed(workspace, root, backend);
        SearchConfig config;
        config.evaluationBackend = backend;
        config.maxDepth = 4;
        config.maxNodes = 256;
        uint32_t lastNode = 0;
        config.cooperate = [](void* context, uint32_t node) { *static_cast<uint32_t*>(context) = node; };
        config.cooperateContext = &lastNode;
        config.shouldStop = [](void* context) { return *static_cast<uint32_t*>(context) >= 128; };
        config.stopContext = &lastNode;
        const auto canceled = workspace.Run(root, config);
        Check(canceled.interrupted && canceled.nodes >= 128 && canceled.nodes <= config.maxNodes,
              "mid-search cancellation obeys node budget");
        DuckChessSearchConfig duck;
        duck.maxNodes = 512;
        duck.maxDepth = 1;
        DuckChessTurn turn;
        DuckChessSearchStats stats;
        workspace.RunDuck(INITIAL_FEN, 32, duck, turn, stats, nullptr, nullptr);
        config.shouldStop = nullptr;
        config.maxNodes = 0;
        config.maxDepth = 2;
        const auto result = workspace.Run(root, config);
        SearchWorkspace fresh;
        const auto control = fresh.Run(root, config);
        Check(result.available && result.completedDepth == 2 && result.score == control.score &&
              result.nodes == control.nodes && result.move.from == control.move.from &&
              result.move.to == control.move.to && result.move.promotion == control.move.promotion,
              "backend and variant switches reset every cached score and restore the search state");
    }
    Check(search_allocation_probe::calls == allocationCount, "search, Seed and variant switching allocate nothing");
    Check(std::memcmp(&root, &saved, sizeof(saved)) == 0, "canceled and complete searches preserve caller board");
    SearchConfig config;
    config.evaluationBackend = EvaluationBackend::Nnue;
    config.maxDepth = 3;
    config.reversibleHalfmoves = 0;
    const auto draw = workspace.Run(Position("8/8/4k3/8/4K3/4P3/8/8 w - - 0 1"), config);
    const auto win = workspace.Run(Position("8/8/4k3/8/4K3/4P3/8/8 b - - 0 1"), config);
    Check(draw.available && draw.score == 0 && win.available && win.score <= -150, "KPK draw and win knowledge");
    config.reversibleHalfmoves = 100;
    const auto clock = workspace.Run(Position("8/8/4k3/8/4K3/4P3/8/8 b - - 100 1"), config);
    const auto mate = workspace.Run(Position("7k/6Q1/6K1/8/8/8/8/8 b - - 100 1"), config);
    Check(clock.terminal && clock.score == 0 && mate.terminal && mate.score == -30000, "draw clock and mate precedence");
    config.reversibleHalfmoves = 0;
    for (const auto* fen : {"7k/5Q2/6K1/8/8/8/8/8 b - - 0 1", "7k/8/8/8/8/8/2B5/K7 w - - 0 1"}) {
        const auto terminal = workspace.Run(Position(fen), config);
        Check(terminal.terminal && !terminal.available && terminal.score == 0, "stalemate and dead material");
    }
}
} // namespace

int main() {
    CheckMoves();
    CheckSearch();
}
