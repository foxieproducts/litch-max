// C++ port of crates/chess-engine/src/see.rs from j3corre/esp32-rust-chess
// (c) 2026 Jan Blaha, MIT. Its SEE derives from tinychess and Dog.
#include "classic_chess_rust_see.hpp"

#include <algorithm>
#include <array>

namespace litch_max::classic_chess::internal {
namespace {

constexpr uint8_t NONE = MCUMAX_SQUARE_INVALID;
constexpr uint8_t COLORS = MCUMAX_BOARD_WHITE | MCUMAX_BOARD_BLACK;
constexpr std::array<int, 8> RAYS = {-17, -15, 15, 17, -16, -1, 1, 16};
constexpr std::array<int, 8> KNIGHTS = {-33, -31, -18, -14, 14, 18, 31, 33};
// mcu-max order: empty, white pawn, black pawn, knight, king, bishop, rook, queen.
constexpr std::array<int16_t, 8> PIECE_VALUES = {0, 100, 100, 320, 20000, 330, 500, 900};

constexpr int Value(const uint8_t piece) {
    return PIECE_VALUES[piece & 7U];
}

class Attackers {
  public:
    Attackers(const mcumax_position& root, const mcumax_position_move move, const uint8_t epVictim)
        : position(root), to(move.to), vacated(move.from), ep(epVictim) {
        for (unsigned i = 0; i < RAYS.size(); ++i) sources[i] = NextOnRay(i, to);
        for (unsigned i = 0; i < KNIGHTS.size(); ++i) {
            const int square = to + KNIGHTS[i];
            const bool knight = (square & 0x88) == 0 && square != vacated &&
                                (position.board[square] & 7U) == MCUMAX_KNIGHT;
            sources[RAYS.size() + i] = knight ? static_cast<uint8_t>(square) : NONE;
        }
    }

    int Cheapest(const uint8_t side) const {
        int selected = -1;
        int leastValue = 20001;
        uint8_t firstSquare = NONE;
        for (unsigned i = 0; i < sources.size(); ++i) {
            const uint8_t square = sources[i];
            if (square == NONE) continue;
            const uint8_t piece = position.board[square];
            if ((piece & COLORS) != side) continue;
            const int value = Value(piece);
            // Rust's lsb() visits a1..h1 before a2..h2; 0x88 starts at a8.
            const uint8_t order = square ^ 0x70U;
            if (value < leastValue || (value == leastValue && order < firstSquare)) {
                selected = static_cast<int>(i);
                leastValue = value;
                firstSquare = order;
            }
        }
        return selected;
    }

    uint8_t Remove(const unsigned index) {
        const uint8_t square = sources[index];
        sources[index] = index < RAYS.size() ? NextOnRay(index, square) : NONE;
        return position.board[square] & 7U;
    }

  private:
    uint8_t NextOnRay(const unsigned index, const uint8_t from) const {
        const int step = RAYS[index];
        for (int square = from + step; (square & 0x88) == 0; square += step) {
            if (square == vacated || square == ep) continue;
            const uint8_t kind = position.board[square] & 7U;
            if (kind == 0U) continue;
            const bool diagonal = index < 4U;
            const bool adjacent = square == to + step;
            const bool pawn = diagonal && (step > 0 ? kind == MCUMAX_PAWN_UPSTREAM
                                                    : kind == MCUMAX_PAWN_DOWNSTREAM);
            if (kind == MCUMAX_QUEEN || kind == (diagonal ? MCUMAX_BISHOP : MCUMAX_ROOK) ||
                (adjacent && (kind == MCUMAX_KING || pawn))) return static_cast<uint8_t>(square);
            break;
        }
        return NONE;
    }

    const mcumax_position& position;
    const uint8_t to, vacated, ep;
    // At most the first attacker on each ray plus the eight knight origins.
    std::array<uint8_t, 16> sources{};
};

} // namespace

int RustStaticExchange(const mcumax_position& position, const mcumax_position_move move) {
    if (((move.from | move.to) & 0x88U) != 0U) return 0;
    const uint8_t kind = position.board[move.from] & 7U;
    if (kind == 0U) return 0;
    const bool pawn = kind == MCUMAX_PAWN_UPSTREAM || kind == MCUMAX_PAWN_DOWNSTREAM;
    const bool promotes = pawn && (move.to < 8U || move.to >= 112U);
    const int movingValue = promotes ? Value(move.promotion == 0U ? MCUMAX_QUEEN : move.promotion) : Value(kind);
    const uint8_t victim = position.board[move.to];
    const bool ep = pawn && victim == 0U && move.to == position.en_passant &&
                    (move.from & 7U) != (move.to & 7U);
    if (victim == 0U && !ep) return promotes ? movingValue - 100 : 0;

    // The upstream capture-promotion branch values only the actual victim and
    // lets a subsequent recapture take the promoted piece at its new value.
    const int capturedValue = ep ? 100 : Value(victim);
    Attackers attackers(position, move, ep ? static_cast<uint8_t>(move.to ^ 16U) : NONE);
    uint8_t side = position.side ^ COLORS;
    int captured = movingValue;
    std::array<int16_t, 32> values;
    unsigned depth = 0;
    int gain = 0;
    while (depth < values.size()) {
        const int next = attackers.Cheapest(side);
        if (next < 0) break;
        const uint8_t attacker = attackers.Remove(static_cast<unsigned>(next));
        side ^= COLORS;
        if (attacker == MCUMAX_KING) {
            if (attackers.Cheapest(side) < 0) gain = captured;
            break;
        }
        values[depth++] = static_cast<int16_t>(captured);
        captured = Value(attacker);
    }
    while (depth > 0U) gain = std::max(0, values[--depth] - gain);
    return capturedValue - gain;
}

} // namespace litch_max::classic_chess::internal
