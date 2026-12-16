#include "litch_max/classic_chess_search.hpp"
#include "classic_chess_endgame_evaluation.hpp"
#include "classic_chess_repetition.hpp"
#include <limits>
#include <new>
#include <type_traits>

namespace litch_max::classic_chess {
namespace {
char PromotionChar(const uint8_t piece) {
    switch (piece) {
        case MCUMAX_QUEEN: return 'q';
        case MCUMAX_ROOK: return 'r';
        case MCUMAX_BISHOP: return 'b';
        case MCUMAX_KNIGHT: return 'n';
        default: return '\0';
    }
}

int SeedLeaf(mcumax_position& child, const internal::EvaluationState& evaluation,
             const bool conversion, const bool fiftyMoveDraw, const bool repetitionDraw) {
    if (repetitionDraw) {
        if (!mcumax_position_any_legal(&child) && mcumax_position_is_check(&child, child.side))
            return -internal::MATE_SCORE + 1;
        return 0;
    }
    if (!conversion) return evaluation.Evaluate(child);
    int score = 0;
    const bool major = internal::TryMajorPieceConversion(child, evaluation, score);
    if (major || fiftyMoveDraw) {
        if (!mcumax_position_any_legal(&child))
            return mcumax_position_is_check(&child, child.side) ? -internal::MATE_SCORE + 1 : 0;
        return fiftyMoveDraw ? 0 : score;
    }
    if (evaluation.NnueHasAtMostThreePieces() && internal::DeadMaterial(child)) return 0;
    return evaluation.Evaluate(child);
}

bool RankImmediate(mcumax_position& root, ThinkCandidate& out, const EvaluationBackend backend,
                   internal::EvaluationState* evaluation, bool conversion = false,
                   uint16_t reversibleHalfmoves = KPK_HALFMOVE_UNKNOWN,
                   const RepetitionHistory* repetitionHistory = nullptr) {
    out = ThinkCandidate{};
    const bool checkHistory = repetitionHistory != nullptr && repetitionHistory->Size() >= 2U;
    const auto rootIdentity = checkHistory ? internal::ComputeRepetitionIdentity(root)
                                           : internal::RepetitionIdentity{};
    if (checkHistory && repetitionHistory->HasTwo(rootIdentity.key)) {
        // A checkmate has priority over repetition; neither a terminal nor a
        // drawn live root should receive a fabricated seed move.
        return false;
    }
    if (evaluation != nullptr) evaluation->Reset(root, backend);
    conversion = conversion && backend == EvaluationBackend::Nnue && evaluation != nullptr;
    const bool knownClock = reversibleHalfmoves != KPK_HALFMOVE_UNKNOWN;
    if (conversion && ((knownClock && reversibleHalfmoves >= 100U) ||
        (evaluation->NnueHasAtMostThreePieces() && internal::DeadMaterial(root)))) return false;
    const bool drawOnQuiet = conversion && knownClock && reversibleHalfmoves == 99U;
    mcumax_position_iterator iterator{};
    mcumax_position_iterator_init(&iterator);
    mcumax_position_move move{};
    int bestScore = std::numeric_limits<int>::min();
    while (mcumax_position_iterator_next(&root, &iterator, &move)) {
        const bool fiftyMoveDraw = drawOnQuiet && (root.board[move.from] & 7U) > MCUMAX_PAWN_DOWNSTREAM &&
            root.board[move.to] == 0U;
        mcumax_position_undo undo{};
        if (!mcumax_position_make_generated(&root, move, &undo)) continue;
        const bool repetitionDraw = checkHistory && repetitionHistory->HasTwo(
            internal::AdvanceRepetitionIdentity(rootIdentity, root, undo).key);
        int score;
        if (evaluation != nullptr) {
            evaluation->MadeChild(root, undo);
            score = -SeedLeaf(root, *evaluation, conversion, fiftyMoveDraw, repetitionDraw);
            evaluation->UnmakingChild(root, undo);
        } else {
            score = repetitionDraw
                ? ((!mcumax_position_any_legal(&root) && mcumax_position_is_check(&root, root.side))
                    ? internal::MATE_SCORE - 1 : 0)
                : -Evaluate(root);
        }
        mcumax_position_unmake(&root, &undo);
        if (out.IsAvailable() && score <= bestScore) continue;
        bestScore = score;
        out.fromSquare = (move.from >> 4U) * 8U + (move.from & 7U);
        out.toSquare = (move.to >> 4U) * 8U + (move.to & 7U);
        out.promotion = PromotionChar(move.promotion);
        out.source = ThinkCandidateSource::Seed;
        out.rootKind = ThinkRootKind::Seed;
        out.score = score;
        out.scoreValid = true;
        out.scoreUnits = ThinkScoreUnits::ClassicPawn100;
        out.scorePerspective = root.side == MCUMAX_BOARD_WHITE ? SideToMove::White : SideToMove::Black;
    }
    return out.IsAvailable();
}

// Isolate neural scratch so a handcrafted caller retains its small stack.
#if defined(__GNUC__)
__attribute__((noinline))
#elif defined(_MSC_VER)
__declspec(noinline)
#endif
bool RankNnue(mcumax_position& root, ThinkCandidate& out) {
    internal::EvaluationState evaluation;
    return RankImmediate(root, out, EvaluationBackend::Nnue, &evaluation);
}
} // namespace

bool FindImmediateCandidate(mcumax_position root, ThinkCandidate& out) {
    return RankImmediate(root, out, EvaluationBackend::Handcrafted, nullptr);
}

bool FindImmediateCandidate(mcumax_position root, ThinkCandidate& out, const EvaluationBackend backend) {
    return backend == EvaluationBackend::Nnue ? RankNnue(root, out) : RankImmediate(root, out, backend, nullptr);
}

bool SearchWorkspace::FindImmediateCandidate(const mcumax_position& position, ThinkCandidate& out,
                                             const EvaluationBackend backend) {
    SearchConfig config;
    config.evaluationBackend = backend;
    return FindImmediateCandidate(position, out, config);
}

bool SearchWorkspace::FindImmediateCandidate(const mcumax_position& position, ThinkCandidate& out,
                                             const SearchConfig& config) {
    static_assert(sizeof(internal::EvaluationState) <= sizeof(m_storage));
    static_assert(alignof(internal::EvaluationState) <= alignof(SearchWorkspace));
    static_assert(std::is_trivially_destructible_v<internal::EvaluationState>);
    auto* evaluation = ::new (m_storage) internal::EvaluationState;
    auto root = position;
    return RankImmediate(root, out, config.evaluationBackend, evaluation,
                         config.majorPieceConversion, config.reversibleHalfmoves,
                         config.repetitionHistory);
}

} // namespace litch_max::classic_chess
