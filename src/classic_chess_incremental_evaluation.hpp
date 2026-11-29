#pragma once

#include <cstdint>

#include <mcu-max-position.h>

#include "classic_chess_nnue.hpp"
#include "litch_max/classic_chess_evaluation.hpp"

namespace litch_max::classic_chess::internal {

inline constexpr int PIECE_PHASE[8] = {0, 0, 0, 1, 0, 1, 2, 4};

// Attacks, mobility, king distance and pawn relationships still read the board.
struct EvaluationTerms {
    int middle[2] = {};
    int end[2] = {};
    uint8_t pawnRanks[2][8] = {};
    uint8_t bishops[2] = {};
    uint8_t queens[2] = {};
    int16_t phase = 0; // At most 62 promoted Queens: 248 units.
};
static_assert(sizeof(EvaluationTerms) == 40U);

void RefreshTerms(const mcumax_position& position, EvaluationTerms& terms);
int EvaluateIncremental(const mcumax_position& position, const EvaluationTerms& terms);
// Both calls see the board after make, before unmake. The undo record holds
// the exact previous pieces on up to four changed squares, including castling.
enum class MoveDirection { Make, Unmake };
void UpdateNnue(NnueAccumulator& accumulator, const mcumax_position& child,
                const mcumax_position_undo& undo, MoveDirection direction);

// Search owns one accumulator, independent of the pure position ABI. Null
// moves change only rules metadata and need no piece-term update.
class EvaluationState {
public:
    EvaluationState() : m_terms{} {}
    void Reset(const mcumax_position& position, EvaluationBackend backend);
    void MadeChild(const mcumax_position& child, const mcumax_position_undo& undo);
    void UnmakingChild(const mcumax_position& child, const mcumax_position_undo& undo);
    int Evaluate(const mcumax_position& position) const;
    bool NnueHasAtMostThreePieces() const {
        return m_backend == EvaluationBackend::Nnue && m_nnue.pieceCount <= 3U;
    }
private:
    union {
        EvaluationTerms m_terms;
        NnueAccumulator m_nnue;
    };
    EvaluationBackend m_backend = EvaluationBackend::Handcrafted;
};

} // namespace litch_max::classic_chess::internal
