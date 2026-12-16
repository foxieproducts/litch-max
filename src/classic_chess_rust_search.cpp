// Adapted from Jan Blaha's ESP32 Rust Chess, chess-engine/src/search.rs (MIT).
// The original notice and source revision are in vendor/esp32-rust-chess.
#include "classic_chess_rust_search.hpp"
#include "classic_chess_root_partition.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <new>
#include <type_traits>

#include "classic_chess_endgame_evaluation.hpp"
#include "classic_chess_move_order.hpp"
#include "classic_chess_repetition.hpp"
#include "classic_chess_rust_endgame.hpp"
#include "classic_chess_rust_order.hpp"
#include "classic_chess_rust_see.hpp"
#include "classic_chess_tt.hpp"

namespace litch_max::classic_chess::rust_port {
namespace {

constexpr int INF = 32767;
constexpr int MATE = internal::MATE_SCORE;
constexpr unsigned PLY_LIMIT = 32U;
// Each active call consumes a charge, including null verification at the same
// ply and the depth-zero handoff to quiescence. The extra null-helper charge
// is conservative when GCC inlines it. Keep the remainder of the board's
// 8192-byte worker stack available for firmware, evaluation and FreeRTOS.
#if defined(LITCH_MAX_TEST_RUST_RECURSION_BYTES)
#if defined(ESP_PLATFORM) || defined(ARDUINO) || defined(__XTENSA__)
#error "The recursion-budget test override is for native fixtures"
#endif
constexpr unsigned RECURSION_BYTES = LITCH_MAX_TEST_RUST_RECURSION_BYTES;
#else
constexpr unsigned RECURSION_BYTES = 4096U;
#endif
constexpr unsigned ALPHA_BETA_BYTES = 288U;
constexpr unsigned QUIESCENCE_BYTES = 160U;
constexpr unsigned NULL_HELPER_BYTES = 64U;
// Include the depth-zero AlphaBeta and the first quiescence frame.
static_assert(ALPHA_BETA_BYTES >= QUIESCENCE_BYTES && RECURSION_BYTES >= 2U * ALPHA_BETA_BYTES + QUIESCENCE_BYTES);
constexpr unsigned MOVE_SLOTS = 384U;
constexpr int MAX_NON_MATE = 29500;
using Move = mcumax_position_move;
using internal::INVALID_MOVE;
using internal::IsCapture;

uint8_t Square64(uint8_t square) { return (square >> 4U) * 8U + (square & 7U); }
uint8_t Square88(uint8_t square) { return (square >> 3U) * 16U + (square & 7U); }

uint16_t Pack(Move move) {
    if (move.from == MCUMAX_SQUARE_INVALID) return 0U;
    return Square64(move.from) | (uint16_t(Square64(move.to)) << 6U) | (uint16_t(move.promotion) << 12U);
}
Move Unpack(uint16_t packed) {
    if (packed == 0U) return INVALID_MOVE;
    return {Square88(packed & 63U), Square88((packed >> 6U) & 63U), static_cast<uint8_t>(packed >> 12U)};
}
char PromotionLetter(uint8_t kind) {
    switch (kind) {
        case MCUMAX_QUEEN: return 'q';
        case MCUMAX_ROOK: return 'r';
        case MCUMAX_BISHOP: return 'b';
        case MCUMAX_KNIGHT: return 'n';
        default: return '\0';
    }
}
bool IsNonPawnMaterial(uint8_t kind) {
    return kind == MCUMAX_KNIGHT || kind == MCUMAX_BISHOP || kind == MCUMAX_ROOK || kind == MCUMAX_QUEEN;
}
unsigned SideIndex(uint8_t side) { return side == MCUMAX_BOARD_WHITE ? 0U : 1U; }

struct Frame {
    mcumax_position_undo undo{};
    mcumax_position_iterator tail{};
    uint16_t start{}, next{}, end{};
    Move overflow = INVALID_MOVE;
    uint8_t capturedKind{};
    bool promoted{};
    bool tactical{};
    bool streamed{};
};

class Search {
public:
    Search(const SearchConfig& request, const mcumax_position& root, const SearchResult& preliminary, const detail::RootPartition* restriction)
        : position(root), config(request), result(preliminary), table(entries), partition(restriction) {
        evaluation.Reset(position, config.evaluationBackend);
        repetition.Reset(position);
        clocks[0] = request.reversibleHalfmoves;
        for (unsigned rank = 0U; rank < 8U; ++rank) {
            for (unsigned file = 0U; file < 8U; ++file) {
                const auto piece = root.board[16U * rank + file];
                if (!piece) continue;
                const auto side = SideIndex(piece & 24U);
                ++pieces[side];
                if (IsNonPawnMaterial(piece & 7U)) ++nonPawn[side];
            }
        }
    }
    SearchResult Iterate();

private:
    mcumax_position position;
    const SearchConfig& config;
    SearchResult result;
    internal::EvaluationState evaluation;
    internal::RepetitionPath<PLY_LIMIT> repetition;
    internal::RustMoveHistory history;
    TtEntry entries[320]{};
    TranspositionTable table;
    std::array<Frame, PLY_LIMIT> frames{};
    std::array<uint16_t, PLY_LIMIT> clocks{};
    std::array<uint8_t, 2> pieces{};
    std::array<uint8_t, 2> nonPawn{};
    std::array<uint16_t, MOVE_SLOTS> moves{};
    std::array<int32_t, MOVE_SLOTS> scores{};
    unsigned top = 0U;
    uint8_t nullRoot = 0U;
    bool stopped = false;
    // Uses existing trailing alignment padding on the qualified 32/64-bit
    // layouts: compact storage and default SearchConfig remain unchanged.
    const detail::RootPartition* partition = nullptr;

    bool Stop() {
        if (!stopped && config.shouldStop != nullptr) stopped = config.shouldStop(config.stopContext);
        return stopped;
    }
    bool HistoryRelevant(uint8_t ply) const {
        return config.repetitionHistory != nullptr && config.repetitionHistory->Size() != 0U &&
            clocks[ply] >= ply;
    }
    bool Visit() {
        if (stopped || (config.maxNodes && result.nodes >= config.maxNodes &&
            (result.completedDepth || result.nodes >= config.firstRootNodeReserve))) {
            stopped = true;
            return false;
        }
        ++result.nodes;
        if (config.cooperate) config.cooperate(config.cooperateContext, result.nodes);
        if ((result.nodes & 63U) == 0U) {
            config.progressObserver.Publish(result.nodes);
            Stop();
        }
        return !stopped;
    }
    bool OpponentHasMateInOne() {
        // The caller is out of check. Ask what the opponent could do after a
        // pass, with en passant expired. Count every legal checking child.
        const uint8_t side = position.side;
        const uint8_t ep = position.en_passant;
        position.side ^= MCUMAX_BOARD_WHITE | MCUMAX_BOARD_BLACK;
        position.en_passant = MCUMAX_SQUARE_INVALID;
        mcumax_position_iterator iterator;
        mcumax_position_iterator_init(&iterator);
        Move move;
        bool mate = false;
        unsigned examined = 0U;
        while (!mate && !stopped && mcumax_position_iterator_next(&position, &iterator, &move)) {
            if ((++examined & 7U) == 0U && Stop()) break;
            mcumax_position_undo undo;
            if (!mcumax_position_make_generated(&position, move, &undo)) continue;
            if (mcumax_position_is_check(&position, side) && Visit()) {
                mate = !mcumax_position_any_legal(&position);
            }
            mcumax_position_unmake(&position, &undo);
        }
        position.side = side;
        position.en_passant = ep;
        return mate;
    }
    int Leaf(uint8_t ply) const {
        if (nullRoot) return evaluation.Evaluate(position);
        int score;
        if (config.majorPieceConversion && (pieces[0] == 1U || pieces[1] == 1U) &&
            internal::TryRustLoneKing(position, score)) return score;
        return internal::EvaluateEndgame(position, clocks[ply], evaluation);
    }
    bool Terminal(uint8_t ply, bool checked, int& value, bool stackLimit = false) {
        const auto* history = nullRoot != 0U || clocks[ply] < ply ? nullptr : config.repetitionHistory;
        const bool draw = repetition.Repeated(ply, nullRoot, history) || internal::DeadMaterial(position) ||
            (clocks[ply] != UINT16_MAX && clocks[ply] >= 100U);
        if (!draw && ply + 1U < PLY_LIMIT && !stackLimit) return false;
        // A checkmating move has priority over the clock. At the stack limit
        // a legal position still receives an evaluation, including stalemate.
        if (!mcumax_position_any_legal(&position)) value = checked ? -MATE + ply : 0;
        else if (draw) value = 0;
        else {
            ++result.horizonNodes;
            if (stackLimit) ++result.stackLimitedNodes;
            value = Leaf(ply);
        }
        return true;
    }
    uint64_t Key(uint8_t ply) const {
        // The KPK probe and draw adjudication depend on the reversible clock.
        const auto clockKey = uint64_t(clocks[ply]) * UINT64_C(0x9e3779b97f4a7c15);
        return MateThreatKey(repetition.Key(ply) ^ clockKey, ply, config.mateThreatExtension);
    }
    bool Probe(uint64_t key, TtHit& hit) {
        return !nullRoot && config.cacheMode != CacheMode::Disabled && table.Probe(key, hit);
    }
    void Store(uint64_t key, int depth, int score, int alpha, int beta, uint16_t best, int eval, uint8_t ply) {
        if (nullRoot || config.cacheMode == CacheMode::Disabled || stopped || HistoryRelevant(ply)) return;
        Bound bound = score <= alpha ? Bound::Upper : score >= beta ? Bound::Lower : Bound::Exact;
        table.Store(key, bound, depth, ScoreToTt(score, ply), score > alpha ? best : 0U, eval);
    }
    bool Generate(mcumax_position_iterator& iterator, bool tactical, Move& move) {
        return tactical ? mcumax_position_iterator_next_tactical(&position, &iterator, &move)
                        : mcumax_position_iterator_next(&position, &iterator, &move);
    }
    void BeginMoves(uint8_t ply, bool tactical, bool qsearch, Move first, Move second, uint8_t previousTarget) {
        auto& frame = frames[ply];
        frame.start = frame.next = static_cast<uint16_t>(top);
        frame.tactical = tactical;
        frame.overflow = INVALID_MOVE;
        frame.streamed = false;
        mcumax_position_iterator_init(&frame.tail);
        Move move{};
        while (Generate(frame.tail, tactical, move)) {
            if (top == MOVE_SLOTS) { frame.overflow = move; break; }
            moves[top] = Pack(move);
            scores[top] = qsearch ? internal::RustStaticExchange(position, move)
                                  : history.Score(position, move, first, second, previousTarget);
            ++top;
            if ((top & 15U) == 0U && Stop()) break;
        }
        frame.end = static_cast<uint16_t>(top);
    }
    bool Next(Frame& frame, Move& move) {
        if (frame.next < frame.end) {
            auto best = frame.next;
            for (auto index = frame.next + 1U; index < frame.end; ++index) {
                if (scores[index] > scores[best]) best = index;
            }
            std::swap(moves[best], moves[frame.next]);
            std::swap(scores[best], scores[frame.next]);
            move = Unpack(moves[frame.next++]);
            return true;
        }
        // Only the resident prefix is sorted. The saved generator yields every
        // remaining move exactly once even when an unusually wide line fills RAM.
        if (frame.overflow.from != MCUMAX_SQUARE_INVALID) {
            move = frame.overflow;
            frame.overflow = INVALID_MOVE;
            frame.streamed = true;
            return true;
        }
        return frame.streamed && Generate(frame.tail, frame.tactical, move);
    }
    void RewardCutoff(const Frame& frame, Move cutoff, int depth, uint8_t previousTarget) {
        if (nullRoot) return;
        for (auto index = frame.start; index < frame.next; ++index) {
            history.UpdateTried(position, Unpack(moves[index]), cutoff, depth, previousTarget);
        }
        if (frame.streamed) history.UpdateTried(position, cutoff, cutoff, depth, previousTarget);
    }
    bool Make(Move move, uint8_t ply, bool capture) {
        auto& frame = frames[ply];
        auto& undo = frame.undo;
        const auto side = SideIndex(position.side);
        const auto kind = position.board[move.from] & 7U;
        const auto victim = position.board[move.to] & 7U;
        if (!mcumax_position_make_generated(&position, move, &undo)) return false;
        frame.capturedKind = capture ? (victim ? victim : MCUMAX_PAWN_UPSTREAM) : 0U;
        frame.promoted = (kind == MCUMAX_PAWN_UPSTREAM || kind == MCUMAX_PAWN_DOWNSTREAM) &&
                         IsNonPawnMaterial(position.board[move.to] & 7U);
        if (frame.capturedKind) {
            --pieces[side ^ 1U];
            if (IsNonPawnMaterial(frame.capturedKind)) --nonPawn[side ^ 1U];
        }
        if (frame.promoted) ++nonPawn[side];
        evaluation.MadeChild(position, undo);
        repetition.MadeChild(position, undo, ply);
        clocks[ply + 1U] = (capture || kind == MCUMAX_PAWN_UPSTREAM || kind == MCUMAX_PAWN_DOWNSTREAM)
            ? 0U : clocks[ply] == UINT16_MAX ? UINT16_MAX : static_cast<uint16_t>(std::min(100U, clocks[ply] + 1U));
        return true;
    }
    void Unmake(uint8_t ply) {
        const auto& frame = frames[ply];
        const auto& undo = frame.undo;
        const auto side = SideIndex(undo.side);
        if (frame.capturedKind) {
            ++pieces[side ^ 1U];
            if (IsNonPawnMaterial(frame.capturedKind)) ++nonPawn[side ^ 1U];
        }
        if (frame.promoted) --nonPawn[side];
        evaluation.UnmakingChild(position, undo);
        mcumax_position_unmake(&position, &undo);
    }
    // stackLeft is the budget after reserving this function's own frame.
    int Quiescence(int alpha, int beta, uint8_t ply, unsigned stackLeft);
    int AlphaBeta(int depth, int alpha, int beta, uint8_t ply, uint8_t nullDepth,
                  Move previous, bool previousCapture, uint16_t& hint, unsigned stackLeft);
    int NullProbe(int depth, int beta, uint8_t ply, uint8_t nullDepth, unsigned childStack);
    void Publish(uint16_t move, int score, uint8_t depth);
};

int Search::Quiescence(int alpha, int beta, uint8_t ply, unsigned stackLeft) {
    if (!Visit()) return 0;
    const bool checked = mcumax_position_is_check(&position, position.side);
    int terminal;
    if (Terminal(ply, checked, terminal, stackLeft < QUIESCENCE_BYTES)) return terminal;
    const int originalAlpha = alpha;
    const auto key = Key(ply);
    const auto stackHitsAtEntry = result.stackLimitedNodes;
    int eval = NO_EVAL;
    int best = -INF;
    if (!checked) {
        // Search only tactical continuations after stand pat. A stalemate
        // receives zero even when its static score would cause a cutoff.
        if (!mcumax_position_any_legal(&position)) return 0;
        TtHit hit{};
        eval = config.quiescenceCache && Probe(key, hit) && hit.staticEval != NO_EVAL ? hit.staticEval : Leaf(ply);
        ++result.horizonNodes;
        best = eval;
        if (best >= beta) return best;
        alpha = std::max(alpha, best);
    }
    BeginMoves(ply, !checked, true, INVALID_MOVE, INVALID_MOVE, MCUMAX_SQUARE_INVALID);
    auto& frame = frames[ply];
    uint16_t bestMove = 0U;
    unsigned played = 0U;
    Move move;
    while (!stopped && Next(frame, move)) {
        if (!checked) {
            int exchange = frame.streamed ? internal::RustStaticExchange(position, move) : scores[frame.next - 1U];
            if (exchange < 0) continue;
        }
        const bool capture = IsCapture(position, move);
        if (!Make(move, ply, capture)) continue;
        ++played;
        const int score = -Quiescence(-beta, -alpha, ply + 1U, stackLeft - QUIESCENCE_BYTES);
        Unmake(ply);
        if (stopped) break;
        if (score > best) {
            best = score;
            bestMove = Pack(move);
            if (score >= beta) break;
            alpha = std::max(alpha, score);
        }
        if (played >= 3U && best >= MAX_NON_MATE) break;
    }
    top = frame.start;
    if (stopped) return 0;
    if (checked && played == 0U) best = -MATE + ply;
    if (config.quiescenceCache && !HistoryRelevant(ply) && stackHitsAtEntry == result.stackLimitedNodes) {
        Store(key, 0, best, originalAlpha, beta, bestMove, eval, ply);
    }
    return best;
}

int Search::NullProbe(int depth, int beta, uint8_t ply, uint8_t nullDepth, unsigned childStack) {
    const uint8_t side = position.side;
    const uint8_t ep = position.en_passant;
    const uint8_t previousRoot = nullRoot;
    position.side ^= 24U;
    position.en_passant = MCUMAX_SQUARE_INVALID;
    nullRoot = ply + 1U;
    clocks[ply + 1U] = UINT16_MAX;
    repetition.MadeNullChild(position, ply);
    uint16_t ignore = 0U;
    const int score = -AlphaBeta(depth, -beta, -beta + 1, ply + 1U, nullDepth + 1U, INVALID_MOVE, false, ignore, childStack);
    nullRoot = previousRoot;
    position.side = side;
    position.en_passant = ep;
    return score;
}

int Search::AlphaBeta(int depth, int alpha, int beta, uint8_t ply, uint8_t nullDepth,
                      Move previous, bool previousCapture, uint16_t& hint, unsigned stackLeft) {
    if (depth <= 0 && stackLeft >= QUIESCENCE_BYTES) {
        return Quiescence(alpha, beta, ply, stackLeft - QUIESCENCE_BYTES);
    }
    if (!Visit()) return 0;
    const bool checked = mcumax_position_is_check(&position, position.side);
    int terminal;
    if (Terminal(ply, checked, terminal, stackLeft < ALPHA_BETA_BYTES)) return terminal;
    const unsigned childStack = stackLeft - ALPHA_BETA_BYTES;
    const auto stackHitsAtEntry = result.stackLimitedNodes;
    const bool root = ply == 0U;
    const bool pv = beta - alpha > 1;
    const int originalAlpha = alpha;
    const auto key = Key(ply) ^ (root && partition ? partition->Salt() : 0ULL);
    TtHit hit{};
    const bool cached = Probe(key, hit);
    if (cached) {
        if (hit.move) ++result.cacheOrderHits;
        if (config.cacheMode == CacheMode::Bounds && !pv && hit.depth >= depth) {
            // A legal reversible path can introduce a draw even with identical
            // piece placement. Only a zeroing move erases that earlier history.
            if (!HistoryRelevant(ply) && clocks[ply] == 0U) {
                const int score = ScoreFromTt(hit.score, ply);
                if (CanUseBound(hit.bound, score, alpha, beta)) {
                    ++result.cacheCutoffs;
                    if (hit.move) hint = hit.move;
                    return score;
                }
            } else {
                ++result.reversibleBoundRefusals;
            }
        }
    } else if (pv && depth >= 4) {
        --depth; // Internal iterative reduction at a PV node without a hint.
    }
    if ((pv && cached) || (!pv && cached && hit.move)) {
        const int low = std::max(alpha, -MATE + int(ply));
        if (low >= std::min(beta, MATE - int(ply) - 1)) return low;
    }

    const bool mateThreat = config.mateThreatExtension && ply <= 2U && !checked && !nullRoot && OpponentHasMateInOne();
    if (stopped) return 0;
    // An entry searched with the extension satisfies its nominal input
    // depth. A later, deeper request in this same domain must extend too.
    const int cacheDepth = depth;
    if (mateThreat) depth += 2;
    int eval = NO_EVAL;
    bool futility = false;
    if (!mateThreat && !root && !checked && depth <= 7 && beta <= MAX_NON_MATE) {
        eval = cached && hit.staticEval != NO_EVAL ? hit.staticEval : Leaf(ply);
        futility = depth <= 2;
        // Pruning before move generation must preserve Litch's stalemate contract.
        if (eval - depth * 121 > beta) return mcumax_position_any_legal(&position) ? (beta + eval) / 2 : 0;
        if (!pv && (!cached || hit.move == 0U) && depth <= 3 && eval + 350 + depth * 150 < alpha) {
            return Quiescence(alpha, beta, ply, stackLeft - QUIESCENCE_BYTES);
        }
    }
    if (!mateThreat && config.nullMovePruning && childStack >= NULL_HELPER_BYTES && depth >= 2 && !checked && !root &&
        nullDepth < 2U && nonPawn[SideIndex(position.side)] && mcumax_position_any_legal(&position)) {
        const int reduced = std::max(0, depth - (depth > 6 ? 4 : 3));
        const int nullScore = NullProbe(reduced, beta, ply, nullDepth, childStack - NULL_HELPER_BYTES);
        if (stopped) return 0;
        if (nullScore >= beta) {
            uint16_t ignored = 0U;
            const int verified = AlphaBeta(reduced, beta - 1, beta, ply, nullDepth, previous, previousCapture, ignored, childStack);
            if (stopped) return 0;
            if (verified >= beta) return std::abs(nullScore) >= MAX_NON_MATE ? beta : nullScore;
        }
    }

    const uint16_t preferred = cached && hit.move ? hit.move : root ? hint : 0U;
    const Move sibling = Unpack(hint);
    const Move nextPreference = hint != 0U && IsCapture(position, sibling) ? sibling : INVALID_MOVE;
    const uint8_t previousTarget = previous.from == MCUMAX_SQUARE_INVALID ? MCUMAX_SQUARE_INVALID : previous.to;
    BeginMoves(ply, false, false, Unpack(preferred), nextPreference, previousTarget);
    auto& frame = frames[ply];
    const bool single = frame.end == frame.start + 1U && frame.overflow.from == MCUMAX_SQUARE_INVALID;
    const int childDepth = depth - 1 + int(checked || single);
    int best = -INF;
    int played = 0;
    uint16_t childHint = 0U;
    Move move;
    while (!stopped && Next(frame, move)) {
        const auto packed = Pack(move);
        if (root && partition && !partition->Allows(packed)) continue;
        const bool capture = IsCapture(position, move);
        const bool quiet = !capture && move.promotion == 0U;
        if (futility && !pv && played > 0 && !single && quiet &&
            packed != preferred && eval + 180 + depth * 150 < alpha) continue;
        if (!Make(move, ply, capture)) continue;
        const int fullDepth = childDepth + int(previousCapture && previousTarget == move.to && capture);
        int score;
        if (played == 0 || !config.principalVariationSearch) {
            score = -AlphaBeta(fullDepth, -beta, -alpha, ply + 1U, nullDepth, move, capture, childHint, childStack);
        } else {
            bool reduce = config.lateQuietReduction && !mateThreat && !checked && depth >= 2 && played >= 4 && quiet;
            // A late quiet move can itself create a mate-in-one threat. Its
            // reduced scout could reach quiescence before the defender's
            // threat extension runs. Search such a move at its normal depth.
            if (reduce && config.mateThreatExtension && ply < 2U && !nullRoot &&
                !mcumax_position_is_check(&position, position.side) && OpponentHasMateInOne()) reduce = false;
            int nextDepth = fullDepth;
            if (reduce) {
                nextDepth = pv ? (played >= 6 ? childDepth * 2 / 3 : childDepth - 1)
                               : std::max(0, childDepth - int(internal::RustLmrReduction(depth, played)));
            }
            ++result.scoutSearches;
            score = -AlphaBeta(nextDepth, -alpha - 1, -alpha, ply + 1U, nullDepth, move, capture, childHint, childStack);
            if (stopped) ++result.scoutInterruptions;
            if (!stopped && reduce && score > alpha) {
                score = -AlphaBeta(depth - 1, -alpha - 1, -alpha, ply + 1U, nullDepth, move, capture, childHint, childStack);
            }
            if (!stopped && score > alpha && score < beta) {
                ++result.pvResearches;
                score = -AlphaBeta(depth - 1, -beta, -alpha, ply + 1U, nullDepth, move, capture, childHint, childStack);
                if (stopped) ++result.pvResearchInterruptions;
            }
        }
        Unmake(ply);
        if (stopped) break;
        ++played;
        if (score > best) {
            best = score;
            hint = packed;
            if (score >= beta) {
                RewardCutoff(frame, move, depth, previousTarget);
                break;
            }
            alpha = std::max(alpha, score);
        }
    }
    top = frame.start;
    if (stopped) return 0;
    if (played == 0) {
        hint = 0U;
        best = checked ? -MATE + ply : 0;
    }
    // A bound that depends on a stack-limited leaf could be reused on a
    // different path with enough stack to continue searching.
    if (stackHitsAtEntry == result.stackLimitedNodes) {
        Store(key, cacheDepth, best, originalAlpha, beta, hint, eval, ply);
    }
    return best;
}

void Search::Publish(uint16_t best, int score, uint8_t depth) {
    result.move = Unpack(best);
    result.score = static_cast<int16_t>(score);
    result.completedDepth = depth;
    result.available = depth >= config.minimumDepth;
    result.preliminaryOnly = false;
    ThinkCandidate candidate;
    candidate.fromSquare = Square64(result.move.from);
    candidate.toSquare = Square64(result.move.to);
    candidate.promotion = PromotionLetter(result.move.promotion);
    candidate.completedDepth = depth;
    candidate.rootKind = ThinkRootKind::ClassicFull;
    candidate.score = result.score;
    candidate.scoreValid = true;
    candidate.scoreUnits = ThinkScoreUnits::ClassicPawn100;
    candidate.scorePerspective = position.side == MCUMAX_BOARD_WHITE ? SideToMove::White : SideToMove::Black;
    candidate.completedNodes = result.nodes;
    config.progressObserver.Publish(result.nodes);
    config.candidateObserver.RootCompleted(candidate);
    if (result.available) config.candidateObserver.Publish(candidate);
}

SearchResult Search::Iterate() {
    int alpha = -INF, beta = INF;
    int widenLow = 75, widenHigh = 75;
    unsigned lowRetries = 0U, highRetries = 0U;
    uint16_t bestHint = Pack(config.rootPreferred);
#if defined(LITCH_MAX_MOBILE_RECURSION) && LITCH_MAX_MOBILE_RECURSION
    const unsigned recursionBytes = config.extendedMobileRecursion ? 16U * 1024U : RECURSION_BYTES;
#else
    constexpr unsigned recursionBytes = RECURSION_BYTES;
#endif
    const unsigned maxFullDepth = (recursionBytes - QUIESCENCE_BYTES) / ALPHA_BETA_BYTES - 1U;
    const auto limit = std::min<unsigned>(std::min(PLY_LIMIT - 1U, maxFullDepth), config.maxDepth);
    for (uint8_t depth = 1U; depth <= limit && !Stop();) {
        table.NewSearch();
        uint16_t best = bestHint;
        // A stand-alone root that is already drawn or mated has no advertised
        // move. A previous book or completed iteration must not survive it.
        int terminal;
        if (Terminal(0U, mcumax_position_is_check(&position, position.side), terminal)) {
            result.terminal = true;
            result.available = false;
            result.score = static_cast<int16_t>(terminal);
            break;
        }
        const int score = AlphaBeta(depth, alpha, beta, 0U, 0U, INVALID_MOVE, false, best, recursionBytes - ALPHA_BETA_BYTES);
        if (stopped) break;
        if (best == 0U) {
            result.terminal = true;
            result.available = false;
            result.score = static_cast<int16_t>(score);
            break;
        }
        if (score <= alpha) {
            if (lowRetries++ >= 3U) alpha = -INF;
            else { beta = (alpha + beta) / 2; alpha = std::max(-INF, score - widenLow); widenLow += widenLow / 15 + 1; }
        } else if (score >= beta) {
            if (highRetries++ >= 3U) beta = INF;
            else { alpha = (alpha + beta) / 2; beta = std::min(INF, score + widenHigh); widenHigh += widenHigh / 15 + 1; }
        } else {
            // Fail-high/fail-low roots remain private until the retry yields
            // a complete in-window principal variation.
            Publish(best, score, depth);
            bestHint = best;
            if (std::abs(score) > MAX_NON_MATE && MATE - std::abs(score) <= depth) break;
            lowRetries = highRetries = 0U;
            widenLow = widenHigh = 75;
            alpha = std::max(-INF, score - widenLow);
            beta = std::min(INF, score + widenHigh);
            ++depth;
        }
    }
    if (!result.available) result.move = INVALID_MOVE;
    result.interrupted = stopped;
    config.progressObserver.Publish(result.nodes);
    return result;
}

} // namespace

SearchResult Run(void* storage, const mcumax_position& root, const SearchConfig& config,
                 const SearchResult& preliminary, const detail::RootPartition* partition) {
    static_assert(sizeof(Search) <= sizeof(SearchWorkspace), "Rust search must fit the shared Classic/Duck reservation");
    static_assert(alignof(Search) <= alignof(SearchWorkspace));
    static_assert(std::is_trivially_destructible_v<Search>);
    return (::new (storage) Search(config, root, preliminary, partition))->Iterate();
}

std::size_t RequiredBytes() { return sizeof(Search); }

} // namespace litch_max::classic_chess::rust_port
