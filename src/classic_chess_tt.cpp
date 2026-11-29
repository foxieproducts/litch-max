#include "classic_chess_tt.hpp"

#include <algorithm>

namespace litch_max::classic_chess::rust_port {
namespace {
// crates/nnue-core/src/lib.rs at 86d351b5ce89d990fbda38f4ac86dda63473ddb5
constexpr int MAX_NON_MATE = 29500;
constexpr uint8_t BOUND_MASK = 3;
}

std::size_t TranspositionTable::Index(uint64_t hash) const {
    // Upstream takes the high half of low32(hash) * capacity. This also
    // distributes a table with a non-power-of-two entry count.
    const uint64_t product = static_cast<uint64_t>(static_cast<uint32_t>(hash)) * count_;
    return static_cast<std::size_t>(product >> 32);
}

void TranspositionTable::Clear() {
    std::fill_n(entries_, count_, TtEntry{});
    generation_ = 0;
}

void TranspositionTable::NewSearch() {
    generation_ = (generation_ + 1U) & 63U;
}

bool TranspositionTable::Probe(uint64_t hash, TtHit& hit) const {
    const TtEntry& entry = entries_[Index(hash)];
    const uint8_t bound = entry.meta & BOUND_MASK;
    // The Rust entry stores only high32(hash). Retain the complete Litch-Max
    // identity to distinguish positions whose low bits map to the same slot.
    if (bound == 0 || entry.key != hash) return false;
    hit = {entry.move, entry.score, entry.depth, static_cast<Bound>(bound), entry.staticEval};
    return true;
}

void TranspositionTable::Store(uint64_t hash, Bound bound, int depth, int score,
                               uint16_t move, int staticEval) {
    TtEntry& entry = entries_[Index(hash)];
    const bool occupied = (entry.meta & BOUND_MASK) != 0;
    const bool same = occupied && entry.key == hash;
    if (occupied && !same && (entry.meta >> 2) == generation_ && depth < entry.depth)
        return;

    if (same) {
        if (move == 0) move = entry.move;
        if (staticEval == NO_EVAL) staticEval = entry.staticEval;
    }
    entry.key = hash;
    entry.move = move;
    entry.score = static_cast<int16_t>(std::clamp<int>(score, INT16_MIN, INT16_MAX));
    entry.depth = static_cast<int8_t>(std::clamp(depth, -1, 127));
    entry.meta = static_cast<uint8_t>((generation_ << 2) | static_cast<uint8_t>(bound));
    entry.staticEval = static_cast<int16_t>(staticEval);
}

uint32_t TranspositionTable::Hashfull() const {
    const uint32_t sample = std::min(count_, uint32_t{1000});
    uint32_t used = 0;
    for (uint32_t i = 0; i < sample; ++i) {
        const uint8_t meta = entries_[i].meta;
        if ((meta & BOUND_MASK) != 0 && (meta >> 2) == generation_) ++used;
    }
    return used * 1000U / sample;
}

int ScoreToTt(int score, int ply) {
    if (score > MAX_NON_MATE) return score + ply;
    if (score < -MAX_NON_MATE) return score - ply;
    return score;
}

int ScoreFromTt(int score, int ply) {
    if (score > MAX_NON_MATE) return score - ply;
    if (score < -MAX_NON_MATE) return score + ply;
    return score;
}

bool CanUseBound(Bound bound, int score, int alpha, int beta) {
    return bound == Bound::Exact || (bound == Bound::Lower && score >= beta) ||
        (bound == Bound::Upper && score <= alpha);
}

} // namespace litch_max::classic_chess::rust_port
