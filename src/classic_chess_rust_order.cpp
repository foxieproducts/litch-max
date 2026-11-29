// C++ port of the move scoring and history updates in chess-engine/src/search.rs,
// and the LMR formula in chess-engine/build.rs, from j3corre/esp32-rust-chess
// 86d351b5 (Jan Blaha, MIT), derived from tinychess / Dog. See THIRD_PARTY_NOTICES.md.
#include "classic_chess_rust_order.hpp"

#include <algorithm>
#include <limits>

#include "classic_chess_move_order.hpp"

namespace litch_max::classic_chess::internal {
namespace {

constexpr int HISTORY_MAX = 1023;
// mcu-max stores separate white and black pawn kinds. Rust indexes P, N, B, R, Q, K.
constexpr uint8_t RUST_KIND[8] = {0, 0, 0, 1, 5, 2, 3, 4};

unsigned RustSquare(uint8_t square) {
    return (((square & 0x70U) >> 1U) | (square & 7U)) ^ 56U;
}

unsigned Kind(uint8_t piece) { return RUST_KIND[piece & 7U]; }

bool SameMove(const mcumax_position& position, mcumax_position_move a, mcumax_position_move b) {
    if (a.from != b.from || a.to != b.to || ((a.from | a.to) & 0x88U)) return false;
    if (a.promotion == b.promotion) return true;
    // The owned board accepts zero as an alias for queen on a promotion.
    return ((a.promotion == 0 && b.promotion == MCUMAX_QUEEN) ||
            (b.promotion == 0 && a.promotion == MCUMAX_QUEEN)) &&
        (a.to & 0x70U) == (position.side == MCUMAX_BOARD_WHITE ? 0U : 0x70U) &&
        (position.board[a.from] & 7U) == (position.side == MCUMAX_BOARD_WHITE ?
            MCUMAX_PAWN_UPSTREAM : MCUMAX_PAWN_DOWNSTREAM);
}

template<bool Full>
unsigned Slot(uint32_t key) {
    if constexpr (Full) return key;
    // Fold each six-bit group into the slot. For one quiet piece kind or one
    // previous target, all 64 destination squares keep distinct entries.
    return (key + 23U * (key >> 6U) + 17U * (key >> 12U)) & 63U;
}

void UpdateEntry(int16_t& entry, int bonus) {
    bonus = std::clamp(bonus, -HISTORY_MAX, HISTORY_MAX);
    const int magnitude = bonus < 0 ? -bonus : bonus;
    entry = static_cast<int16_t>(entry + bonus - entry * magnitude / HISTORY_MAX);
}

// The table is prepared at compile time from ln(1)..ln(64). Its 4,096 values
// lie in [0, 12], so two fit in each flash byte. No on-board log or setup runs.
constexpr double LOG_VALUES[65] = {
    0.0, 0.0, 0.69314718055994529, 1.0986122886681098,
    1.3862943611198906, 1.6094379124341003, 1.7917594692280550, 1.9459101490553132,
    2.0794415416798357, 2.1972245773362196, 2.3025850929940459, 2.3978952727983707,
    2.4849066497880004, 2.5649493574615367, 2.6390573296152584, 2.7080502011022101,
    2.7725887222397811, 2.8332133440562162, 2.8903717578961645, 2.9444389791664403,
    2.9957322735539909, 3.0445224377234230, 3.0910424533583161, 3.1354942159291497,
    3.1780538303479458, 3.2188758248682006, 3.2580965380214821, 3.2958368660043291,
    3.3322045101752038, 3.3672958299864741, 3.4011973816621555, 3.4339872044851463,
    3.4657359027997265, 3.4965075614664802, 3.5263605246161616, 3.5553480614894135,
    3.5835189384561099, 3.6109179126442243, 3.6375861597263857, 3.6635616461296463,
    3.6888794541139363, 3.7135720667043080, 3.7376696182833684, 3.7612001156935624,
    3.7841896339182610, 3.8066624897703196, 3.8286413964890951, 3.8501476017100584,
    3.8712010109078911, 3.8918202981106265, 3.9120230054281460, 3.9318256327243257,
    3.9512437185814275, 3.9702919135521220, 3.9889840465642745, 4.0073331852324712,
    4.0253516907351496, 4.0430512678345503, 4.0604430105464191, 4.0775374439057197,
    4.0943445622221004, 4.1108738641733114, 4.1271343850450917, 4.1431347263915326,
    4.1588830833596715,
};

constexpr auto BuildReductions() {
    std::array<std::array<uint8_t, 32>, 64> packed{};
    for (unsigned depth = 1; depth < 64; ++depth) {
        for (unsigned played = 0; played < 64; ++played) {
            const auto value = static_cast<uint8_t>(
                LOG_VALUES[depth] * LOG_VALUES[played + 1] * 0.65 + 1.0);
            packed[depth][played / 2] |= static_cast<uint8_t>(value << ((played & 1U) * 4U));
        }
    }
    return packed;
}

constexpr auto REDUCTIONS = BuildReductions();
static_assert(sizeof(REDUCTIONS) == 2048);

} // namespace

template<bool Full>
void BasicRustMoveHistory<Full>::Clear() {
    m_quiet.fill(0);
    m_capture.fill(0);
    m_butterfly.fill(0);
    m_continuation.fill(0);
}

template<bool Full>
int32_t BasicRustMoveHistory<Full>::Score(const mcumax_position& position,
                                         mcumax_position_move move,
                                         mcumax_position_move first,
                                         mcumax_position_move second,
                                         uint8_t previousTarget) const {
    if (((move.from | move.to) & 0x88U) != 0U) return 0;
    if (SameMove(position, first, move)) return std::numeric_limits<int32_t>::max();
    if (SameMove(position, second, move)) return std::numeric_limits<int32_t>::max() - 1;

    const uint8_t piece = position.board[move.from];
    if (!piece) return 0;
    const unsigned kind = Kind(piece);
    const unsigned side = position.side == MCUMAX_BOARD_WHITE ? 0U : 1U;
    const unsigned to = RustSquare(move.to);
    const unsigned quietKey = (side * 6U + kind) * 64U + to;
    int32_t score = 0;
    if (kind == 0U && ((move.to & 0x70U) == 0U || (move.to & 0x70U) == 0x70U)) {
        const unsigned promoted = move.promotion ? Kind(move.promotion) : Kind(MCUMAX_QUEEN);
        score = static_cast<int32_t>(promoted << 19);
    }
    if (IsCapture(position, move)) {
        const unsigned victim = Kind(position.board[move.to]); // empty EP target means pawn
        score += static_cast<int32_t>(victim << 19);
        if (kind != 5U) score += static_cast<int32_t>((4U - kind) << 8);
        score += 16 * m_capture[Slot<Full>(quietKey * 6U + victim)];
    } else {
        score += m_quiet[Slot<Full>(quietKey)];
        score += m_butterfly[Slot<Full>((side * 64U + RustSquare(move.from)) * 64U + to)];
        if ((previousTarget & 0x88U) == 0U) {
            score += m_continuation[Slot<Full>(RustSquare(previousTarget) * 64U + to)];
        }
    }
    return score;
}

template<bool Full>
void BasicRustMoveHistory<Full>::UpdateTried(const mcumax_position& position,
                                            mcumax_position_move move,
                                            mcumax_position_move cutoff, int depth,
                                            uint8_t previousTarget) {
    if (((move.from | move.to | cutoff.from | cutoff.to) & 0x88U) != 0U) return;
    const uint8_t piece = position.board[move.from];
    const bool capture = IsCapture(position, move);
    if (!piece || capture != IsCapture(position, cutoff)) return;
    const int reward = std::clamp(depth, -34, 35) * 30 - 25;
    const int bonus = SameMove(position, move, cutoff) ? reward : -reward;
    const unsigned side = position.side == MCUMAX_BOARD_WHITE ? 0U : 1U;
    const unsigned to = RustSquare(move.to);
    const unsigned quietKey = (side * 6U + Kind(piece)) * 64U + to;
    if (capture) {
        UpdateEntry(m_capture[Slot<Full>(quietKey * 6U + Kind(position.board[move.to]))], bonus);
    } else {
        UpdateEntry(m_quiet[Slot<Full>(quietKey)], bonus);
        UpdateEntry(m_butterfly[Slot<Full>((side * 64U + RustSquare(move.from)) * 64U + to)], bonus);
        if ((previousTarget & 0x88U) == 0U) {
            UpdateEntry(m_continuation[Slot<Full>(RustSquare(previousTarget) * 64U + to)], bonus);
        }
    }
}

template<bool Full>
void BasicRustMoveHistory<Full>::UpdateCutoff(const mcumax_position& position,
                                             const mcumax_position_move* tried,
                                             size_t count, mcumax_position_move cutoff,
                                             int depth, uint8_t previousTarget) {
    for (size_t i = 0; i < count; ++i) {
        UpdateTried(position, tried[i], cutoff, depth, previousTarget);
        if (SameMove(position, tried[i], cutoff)) break;
    }
}

template class BasicRustMoveHistory<false>;
template class BasicRustMoveHistory<true>;

uint8_t RustLmrReduction(int depth, int played) {
    const auto d = static_cast<unsigned>(std::clamp(depth, 0, 63));
    const auto n = static_cast<unsigned>(std::clamp(played, 0, 63));
    return (REDUCTIONS[d][n / 2] >> ((n & 1U) * 4U)) & 0x0fU;
}

} // namespace litch_max::classic_chess::internal
