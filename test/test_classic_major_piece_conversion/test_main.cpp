#include <cstdio>
#include <cstdlib>
#include "litch_max/classic_chess_search.hpp"
#include "../../src/classic_chess_endgame_evaluation.hpp"
#include "../../src/classic_chess_fen.hpp"

namespace {
using namespace litch_max;
using namespace litch_max::classic_chess;
using namespace litch_max::classic_chess::internal;

void Check(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "[MAJOR_PIECE_CONVERSION] %s\n", message);
        std::exit(1);
    }
}

mcumax_position Position(const char* fen) {
    mcumax_position position{};
    mcumax_struct game{};
    Check(TryParseFen(fen, game) && mcumax_position_import(&position, &game), fen);
    return position;
}

int ConversionScore(const char* fen) {
    const auto position = Position(fen);
    EvaluationState state;
    state.Reset(position, EvaluationBackend::Nnue);
    int score = 0;
    Check(TryMajorPieceConversion(position, state, score), fen);
    return score;
}

void CheckMaterial() {
    const int center = ConversionScore("8/8/8/4k3/8/8/8/R3K3 w - - 0 1");
    Check(center > 0 && center < 4000, "finite KRK owner score");
    Check(ConversionScore("8/8/8/4k3/8/8/8/R3K3 b - - 0 1") == -center, "side to move");
    Check(ConversionScore("r3k3/8/8/8/4K3/8/8/8 b - - 0 1") == center, "color mirror");
    Check(ConversionScore("4k3/8/8/8/8/8/8/R3K3 w - - 0 1") > center, "guide king to edge");
    Check(ConversionScore("8/8/8/4k3/8/8/8/1Q2K3 w - - 0 1") > center, "queen material");
    Check(ConversionScore("7K/8/8/8/8/5k2/4Q3/8 b - - 0 1") == 0, "legal capture of loose queen");
    Check(ConversionScore("8/8/8/8/8/5k2/4Q3/4K3 b - - 0 1") < 0, "strong king defends queen");

    for (const auto fen : {"8/8/8/4k3/8/8/2P5/4K3 w - - 0 1",
                           "8/8/8/4k3/8/8/2p5/R3K3 w - - 0 1",
                           "8/8/8/4k3/8/8/2n5/R3K3 w - - 0 1",
                           "8/8/8/4k3/8/8/2B5/4K3 w - - 0 1",
                           "8/8/8/4k3/8/8/8/4K3 w - - 0 1"}) {
        const auto position = Position(fen);
        EvaluationState state;
        state.Reset(position, EvaluationBackend::Nnue);
        int score = 0;
        Check(!TryMajorPieceConversion(position, state, score), "only KQK and KRK qualify");
        Check(EvaluateEndgame(position, 0U, state, true) == EvaluateEndgame(position, 0U, state),
              "other material retains its prior leaf and KPK knowledge");
    }
    const auto rook = Position("8/8/8/4k3/8/8/8/R3K3 w - - 0 1");
    EvaluationState state;
    state.Reset(rook, EvaluationBackend::Handcrafted);
    int ignored = 0;
    Check(!TryMajorPieceConversion(rook, state, ignored), "handcrafted rollback");
    state.Reset(rook, EvaluationBackend::Nnue);
    Check(EvaluateEndgame(rook, 0U, state) == Evaluate(rook, EvaluationBackend::Nnue),
          "raw NNUE is selectable independent of conversion policy");
}

void CheckHandling() {
    SearchWorkspace workspace;
    SearchConfig config;
    config.maxDepth = 1U;
    config.evaluationBackend = EvaluationBackend::Nnue;
    config.majorPieceConversion = true;
    config.reversibleHalfmoves = 99U;
    const auto mate = Position("7k/5Q2/6K1/8/8/8/8/8 w - - 99 1");
    const auto score = workspace.Run(mate, config);
    Check(score.available && score.score == MATE_SCORE - 1, "mate precedes the fifty-move draw");
    ThinkCandidate seed;
    Check(workspace.FindImmediateCandidate(mate, seed, config) && seed.score == MATE_SCORE - 1 &&
          seed.rootKind == ThinkRootKind::Seed && seed.completedDepth == 0U, "real mate in a Seed");
    const auto distant = Position("8/8/8/4k3/8/8/8/R3K3 w - - 99 1");
    Check(workspace.Run(distant, config).score == 0, "clock draw before geometric score");
    Check(workspace.FindImmediateCandidate(distant, seed, config) && seed.score == 0,
          "Seed respects an authoritative clock");
    config.reversibleHalfmoves = 100;
    Check(!workspace.FindImmediateCandidate(distant, seed, config), "already drawn root");
    config.reversibleHalfmoves = KPK_HALFMOVE_UNKNOWN;
    for (const auto fen : {"7k/5Q2/6K1/8/8/8/8/8 b - - 0 1", "8/8/8/4k3/8/8/8/4K3 w - - 0 1"}) {
        const auto drawn = Position(fen);
        const auto result = workspace.Run(drawn, config);
        Check(result.terminal && result.score == 0 && !result.available, "stalemate/dead adjudication");
        Check(!workspace.FindImmediateCandidate(drawn, seed, config), "no Seed for a terminal draw");
    }
}
}

int main() {
    CheckMaterial();
    CheckHandling();
}
