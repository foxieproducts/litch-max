// Scalar inference for the ESP32 Rust Chess network. See THIRD_PARTY_NOTICES.md.
#include "classic_chess_nnue.hpp"
#include "classic_chess_nnue_pie.hpp"

#include <algorithm>
#include <limits>

namespace litch_max::classic_chess::internal {
namespace {

constexpr int HIDDEN = 128;
constexpr int QA = 127;
constexpr int QB = 64;
constexpr int SCORE_SCALE = 400;
constexpr int MAX_NON_MATE = 29500;

struct NetworkWeights {
    int8_t features[768][HIDDEN];
    int16_t featureBias[HIDDEN];
    int8_t output[8][2][HIDDEN];
    int32_t outputBias[8];
};

// Only the typed tensors are linked. The original file and its little-endian
// decoder are development inputs. Every feature/output row starts on 64 bytes.
alignas(64) constexpr NetworkWeights NETWORK =
#include "classic_chess_nnue_data.inc"
;
static_assert(sizeof(NETWORK) == 100640);

constexpr bool ArithmeticFits() {
    // Even a nonstandard setup with all 64 squares occupied fits in int16.
    constexpr int maxFeatureDelta = 64 * 128;
    for (const auto bias : NETWORK.featureBias) {
        if (bias < std::numeric_limits<int16_t>::min() + maxFeatureDelta ||
            bias > std::numeric_limits<int16_t>::max() - maxFeatureDelta) return false;
    }
    // The complete dot product, each partial sum and the final scaled
    // numerator fit in signed 32 bits with these specific biases and weights.
    constexpr int64_t maxDot = 2LL * HIDDEN * QA * QA * 128;
    for (const int64_t bias : NETWORK.outputBias) {
        const auto magnitude = bias < 0 ? -bias : bias;
        if ((maxDot / QA + magnitude) * SCORE_SCALE > std::numeric_limits<int32_t>::max())
            return false;
    }
    return maxDot <= std::numeric_limits<int32_t>::max();
}
static_assert(ArithmeticFits());

struct FeatureRows {
    const int8_t* white;
    const int8_t* black;
};

FeatureRows Rows(uint8_t piece, uint8_t square) {
    // mcu-max kinds: empty, two pawn directions, N, K, B, R, Q. The network
    // uses P, N, B, R, Q, K. A moved flag has no effect on either perspective.
    constexpr uint8_t KIND[] = {0, 0, 0, 1, 5, 2, 3, 4};
    const unsigned kindBase = 64U * KIND[piece & 7U];
    const unsigned blackSquare = ((square & 0x70U) >> 1U) | (square & 7U);
    const unsigned whiteSquare = blackSquare ^ 56U;
    const bool whitePiece = (piece & 24U) == MCUMAX_BOARD_WHITE;
    return {
        NETWORK.features[(whitePiece ? 0U : 384U) + kindBase + whiteSquare],
        NETWORK.features[(whitePiece ? 384U : 0U) + kindBase + blackSquare]
    };
}

template<int Delta>
void Update(int16_t* lanes, const int8_t* row) {
    for (int i = 0; i < HIDDEN; ++i) lanes[i] += Delta * row[i];
}

void ReplaceRow(int16_t* lanes, const int8_t* removed, const int8_t* added) {
    if (nnue::pie::TryReplace(lanes, removed, added)) return;
    for (int i = 0; i < HIDDEN; ++i) lanes[i] += added[i] - removed[i];
}

int32_t Dot(const int16_t* lanes, const int8_t* weights) {
    int32_t sum = 0;
    if (nnue::pie::TryDot(lanes, weights, sum)) return sum;
    for (int i = 0; i < HIDDEN; ++i) {
        const int32_t t = std::clamp<int>(lanes[i], 0, QA);
        sum += t * t * weights[i];
    }
    return sum;
}

} // namespace

void NnueAccumulator::Reset(const mcumax_position& position) {
    std::copy_n(NETWORK.featureBias, HIDDEN, lanes[0]);
    std::copy_n(NETWORK.featureBias, HIDDEN, lanes[1]);
    pieceCount = 0;
    for (unsigned square = 0; square < 128; square = (square + 9U) & ~8U) {
        const auto piece = position.board[square];
        if (piece != 0U) Add(piece, static_cast<uint8_t>(square));
    }
}

void NnueAccumulator::Add(uint8_t piece, uint8_t square) {
    const auto rows = Rows(piece, square);
    Update<1>(lanes[0], rows.white);
    Update<1>(lanes[1], rows.black);
    ++pieceCount;
}

void NnueAccumulator::Remove(uint8_t piece, uint8_t square) {
    const auto rows = Rows(piece, square);
    Update<-1>(lanes[0], rows.white);
    Update<-1>(lanes[1], rows.black);
    --pieceCount;
}

void NnueAccumulator::Replace(uint8_t removedPiece, uint8_t from, uint8_t addedPiece, uint8_t to) {
    const auto removed = Rows(removedPiece, from);
    const auto added = Rows(addedPiece, to);
    ReplaceRow(lanes[0], removed.white, added.white);
    ReplaceRow(lanes[1], removed.black, added.black);
}

int NnueAccumulator::Evaluate(uint8_t boardSide) const {
    // Two kings are bucket zero. The upstream formula is defined on legal
    // piece counts; edited positions can have extra pieces or missing kings.
    const int bucket = (std::clamp<int>(pieceCount, 2, 32) - 2) / 4;
    const int us = boardSide == MCUMAX_BOARD_WHITE ? 0 : 1;
    const auto& weights = NETWORK.output[bucket];
    const int32_t sum = Dot(lanes[us], weights[0]) + Dot(lanes[1 - us], weights[1]);
    // Two divisions rounding towards zero, with the output bias added between.
    const int32_t value = sum / QA + NETWORK.outputBias[bucket];
    return std::clamp<int32_t>(value * SCORE_SCALE / (QA * QB), -MAX_NON_MATE, MAX_NON_MATE);
}

} // namespace litch_max::classic_chess::internal
