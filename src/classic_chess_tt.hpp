#pragma once

#include <cstddef>
#include <cstdint>

// C++ port of ESP32 Rust Chess, crates/chess-engine/src/tt.rs (MIT).
// https://github.com/j3corre/esp32-rust-chess/blob/86d351b5ce89d990fbda38f4ac86dda63473ddb5/crates/chess-engine/src/tt.rs
// Copyright (c) 2026 Jan Blaha. See vendor/esp32-rust-chess/LICENSE.
namespace litch_max::classic_chess::rust_port {

enum class Bound : uint8_t { Exact = 1, Lower = 2, Upper = 3 };
inline constexpr int NO_EVAL = INT16_MIN;

// An empty slot has zero bound bits. Keeping empty storage all zero allows
// a statically allocated table to live entirely in BSS on the ESP32.
struct TtEntry {
    uint64_t key{};
    uint16_t move{};
    int16_t score{};
    int8_t depth{};
    uint8_t meta{};
    int16_t staticEval{};
};
static_assert(sizeof(TtEntry) == 16);

struct TtHit {
    uint16_t move;
    int score;
    int depth;
    Bound bound;
    int staticEval;  // NO_EVAL or the raw side-to-move evaluation
};

// A view over caller-owned slots. Keep it across searches for generation
// aging. Clear when the game, evaluator, or search policy changes.
class TranspositionTable {
public:
    template<std::size_t N>
    explicit TranspositionTable(TtEntry (&entries)[N]) noexcept
        : entries_(entries), count_(N) {
        static_assert(N > 0 && N <= UINT32_MAX);
    }
    TranspositionTable(const TranspositionTable&) = delete;
    TranspositionTable& operator=(const TranspositionTable&) = delete;

    void Clear();
    void NewSearch();
    bool Probe(uint64_t hash, TtHit& hit) const;
    // move=0 and NO_EVAL preserve the old values only on a matching key.
    // Pass ScoreToTt(score, ply) for a search score.
    void Store(uint64_t hash, Bound bound, int depth, int score, uint16_t move,
               int staticEval = NO_EVAL);
    uint32_t Hashfull() const;

private:
    std::size_t Index(uint64_t hash) const;

    TtEntry* entries_;
    uint32_t count_;
    uint8_t generation_{};
};

int ScoreToTt(int score, int ply);
int ScoreFromTt(int score, int ply);
bool CanUseBound(Bound bound, int score, int alpha, int beta);

} // namespace litch_max::classic_chess::rust_port
