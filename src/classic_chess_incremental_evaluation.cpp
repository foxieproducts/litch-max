#include "classic_chess_incremental_evaluation.hpp"

#include <new>

#include "litch_max/classic_chess_tables.hpp"

namespace litch_max::classic_chess::internal {
namespace {

void UpdatePiece(EvaluationTerms& terms, const uint8_t piece, const uint8_t square, const int delta) {
    if (piece == 0U) return;
    const uint8_t type = piece & 7U;
    const unsigned side = (piece & 24U) == MCUMAX_BOARD_WHITE ? 0U : 1U;
    const auto value = SquareValue(type, square, side);
    terms.middle[side] += delta * value.middle;
    terms.end[side] += delta * value.end;
    terms.phase += delta * PIECE_PHASE[type];
    if (type == MCUMAX_PAWN_UPSTREAM || type == MCUMAX_PAWN_DOWNSTREAM) {
        const unsigned file = square & 7U;
        if (type == (side == 0U ? MCUMAX_PAWN_UPSTREAM : MCUMAX_PAWN_DOWNSTREAM)) {
            const uint8_t bit = 1U << (square >> 4U);
            if (delta > 0) terms.pawnRanks[side][file] |= bit;
            else terms.pawnRanks[side][file] &= static_cast<uint8_t>(~bit);
        }
    }
    if (type == MCUMAX_BISHOP) terms.bishops[side] += delta;
    if (type == MCUMAX_QUEEN) terms.queens[side] += delta;
}

void UpdateChangedSquares(EvaluationTerms& terms, const mcumax_position& child,
                          const mcumax_position_undo& undo, const int delta) {
    for (uint8_t index = 0U; index < undo.count; ++index) {
        const uint8_t square = undo.square[index];
        const uint8_t before = undo.piece[index];
        const uint8_t after = child.board[square];
        // Moved flags affect legal moves, but none of these evaluation terms.
        if ((before & 31U) == (after & 31U)) continue;
        UpdatePiece(terms, before, square, -delta);
        UpdatePiece(terms, after, square, delta);
    }
}

} // namespace

void RefreshTerms(const mcumax_position& position, EvaluationTerms& terms) {
    terms = EvaluationTerms{};
    for (int square = 0; square < 128; square = (square + 9) & ~8)
        UpdatePiece(terms, position.board[square], square, 1);
}

void UpdateNnue(NnueAccumulator& accumulator, const mcumax_position& child,
                const mcumax_position_undo& undo, const MoveDirection direction) {
    struct Occupant { uint8_t piece, square; };
    // A legal move displaces at most two pieces (capture or castling).
    Occupant removed[2], added[2];
    unsigned removes = 0U, adds = 0U;
    for (uint8_t i = 0; i < undo.count; ++i) {
        const uint8_t square = undo.square[i];
        const uint8_t before = undo.piece[i] & 31U;
        const uint8_t after = child.board[square] & 31U;
        if (before == after) continue;
        const uint8_t oldPiece = direction == MoveDirection::Make ? before : after;
        const uint8_t newPiece = direction == MoveDirection::Make ? after : before;
        if (oldPiece != 0U) removed[removes++] = {oldPiece, square};
        if (newPiece != 0U) added[adds++] = {newPiece, square};
    }
    while (removes != 0U && adds != 0U) {
        const auto from = removed[--removes];
        const auto to = added[--adds];
        accumulator.Replace(from.piece, from.square, to.piece, to.square);
    }
    while (removes != 0U) {
        const auto from = removed[--removes];
        accumulator.Remove(from.piece, from.square);
    }
    while (adds != 0U) {
        const auto to = added[--adds];
        accumulator.Add(to.piece, to.square);
    }
}

void EvaluationState::Reset(const mcumax_position& position, const EvaluationBackend backend) {
    m_backend = backend;
    if (backend == EvaluationBackend::Nnue) {
        ::new (&m_nnue) NnueAccumulator;
        m_nnue.Reset(position);
    } else {
        ::new (&m_terms) EvaluationTerms;
        RefreshTerms(position, m_terms);
    }
}

void EvaluationState::MadeChild(const mcumax_position& child, const mcumax_position_undo& undo) {
    if (m_backend == EvaluationBackend::Nnue) UpdateNnue(m_nnue, child, undo, MoveDirection::Make);
    else UpdateChangedSquares(m_terms, child, undo, 1);
}

void EvaluationState::UnmakingChild(const mcumax_position& child, const mcumax_position_undo& undo) {
    if (m_backend == EvaluationBackend::Nnue) UpdateNnue(m_nnue, child, undo, MoveDirection::Unmake);
    else UpdateChangedSquares(m_terms, child, undo, -1);
}

int EvaluationState::Evaluate(const mcumax_position& position) const {
    return m_backend == EvaluationBackend::Nnue
        ? m_nnue.Evaluate(position.side) : EvaluateIncremental(position, m_terms);
}

} // namespace litch_max::classic_chess::internal
