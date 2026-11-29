#include "../../src/classic_chess_tt.hpp"
#include "../../src/classic_chess_rust_search.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <type_traits>

namespace {
using namespace litch_max::classic_chess::rust_port;

void Check(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "Rust TT: %s\n", message);
        std::exit(1);
    }
}

void CheckReplacement() {
    TtEntry memory[1];
    TranspositionTable tt(memory);
    TtHit hit{};
    constexpr uint64_t hash = UINT64_C(0xDEADBEEF12345678);
    constexpr uint64_t alias = hash ^ 1;

    Check(!tt.Probe(0, hit) && !tt.Probe(hash, hit) && tt.Hashfull() == 0,
          "empty storage even for the all-zero key");
    tt.Store(hash, Bound::Lower, 5, -42, 0x1234, 17);
    Check(tt.Probe(hash, hit) && hit.move == 0x1234 && hit.score == -42 && hit.depth == 5 &&
          hit.bound == Bound::Lower && hit.staticEval == 17, "stored hit");
    Check(!tt.Probe(alias, hit), "full-key check rejects matching index and upper 32 bits");
    tt.Store(alias, Bound::Upper, 4, 80, 0x4567, 100);
    Check(tt.Probe(hash, hit) && !tt.Probe(alias, hit), "deeper same-generation victim survives");
    tt.Store(hash, Bound::Exact, 2, 10, 0);
    Check(tt.Probe(hash, hit) && hit.depth == 2 && hit.score == 10 &&
          hit.bound == Bound::Exact && hit.move == 0x1234 && hit.staticEval == 17,
          "even a shallow same-key update retains missing move and evaluation");
    tt.Store(alias, Bound::Upper, 2, 12, 0);
    Check(tt.Probe(alias, hit) && !tt.Probe(hash, hit) && hit.move == 0 && hit.staticEval == NO_EVAL,
          "equal-depth collision replaces and inherits no payload");
    tt.Store(alias, Bound::Lower, 999, -40000, 0x9876, -29500);
    Check(tt.Probe(alias, hit) && hit.depth == 127 && hit.score == INT16_MIN &&
          hit.move == 0x9876 && hit.staticEval == -29500, "depth and negative score saturation");
    tt.NewSearch();
    Check(tt.Hashfull() == 0 && tt.Probe(alias, hit), "old generation remains probeable");
    tt.Store(0, Bound::Exact, -9, 40000, 0);
    Check(tt.Probe(0, hit) && hit.depth == -1 && hit.score == INT16_MAX &&
          hit.staticEval == NO_EVAL && tt.Hashfull() == 1000, "fresh search may replace deeper old key");
    tt.Clear();
    Check(tt.Hashfull() == 0 && !tt.Probe(0, hit), "clear removes all hits");
    tt.Store(0, Bound::Exact, 4, 0, 0, 0);
    for (int i = 0; i < 63; ++i) tt.NewSearch();
    Check(tt.Hashfull() == 0, "generation 63 does not match generation zero");
    tt.NewSearch();
    tt.Store(alias, Bound::Exact, 3, 1, 1);
    Check(tt.Hashfull() == 1000 && tt.Probe(0, hit) && hit.staticEval == 0 &&
          !tt.Probe(alias, hit), "six-bit wrap and zero evaluation");
}

template<uint32_t N>
void CheckFillAndSample() {
    TtEntry entries[N];
    TranspositionTable tt(entries);
    TtHit hit{};
    // Smallest low 32 bits mapping to each slot via multiply-high indexing.
    const auto hashForSlot = [](uint32_t slot) {
        return (static_cast<uint64_t>(slot) * (UINT64_C(1) << 32) + N - 1) / N;
    };
    constexpr uint32_t sample = std::min(N, uint32_t{1000});
    for (uint32_t i = N; i-- > 0;) {
        tt.Store(hashForSlot(i), Bound::Exact, 7, static_cast<int>(i), 1);
        const uint32_t sampled = i >= sample ? 0 : sample - i;
        Check(tt.Hashfull() == sampled * 1000U / sample, "hashfull uses the first 1,000 or fewer slots");
    }
    for (uint32_t i = 0; i < N; ++i)
        Check(tt.Probe(hashForSlot(i), hit) && hit.score == static_cast<int>(i),
              "every slot reachable without collisions for this capacity");
    tt.NewSearch();
    tt.Store(hashForSlot(0), Bound::Exact, 1, 45, 0, 29500);
    Check(tt.Hashfull() == 1000U / sample && tt.Probe(hashForSlot(0), hit) &&
          hit.staticEval == 29500 && hit.move == 1, "refreshes only the visited generation");
}

void CheckMateThreatDomains() {
    // Force every domain into the very same physical slot. Its best move and
    // bounds apply only when the remaining threat horizon also matches.
    constexpr uint64_t position = UINT64_C(0x456789abcdef0123);
    TtEntry memory[1];
    TranspositionTable tt(memory);
    TtHit hit{};
    for (uint8_t stored = 0; stored <= 3; ++stored) {
        const auto key = MateThreatKey(position, stored, true);
        tt.Store(key, Bound::Exact, 4, 27, 0x1234);
        for (uint8_t probe = 0; probe <= 6; ++probe) {
            const bool compatible = stored == probe || (stored == 3 && probe >= 3);
            Check(tt.Probe(MateThreatKey(position, probe, true), hit) == compatible,
                  "bounds never cross differing near-root extension horizons");
            if (compatible) Check(hit.move == 0x1234 && hit.score == 27, "same horizon retains move and score");
            Check(MateThreatKey(position, probe, false) == position, "the original policy keeps its TT key");
        }
        tt.Clear();
    }
}

void CheckScoresAndBounds() {
    for (const int score : {-30000, -29995, -29501, -29500, -1, 0, 1, 29500, 29501, 29995, 30000}) {
        for (int ply = 0; ply <= 63; ++ply) {
            const int stored = ScoreToTt(score, ply);
            const int direction = (score > 29500) - (score < -29500);
            Check(stored == score + direction * ply && ScoreFromTt(stored, ply) == score &&
                  ScoreFromTt(stored, ply + 2) == score - direction * 2,
                  "mate distance is root-relative after probing at another ply");
        }
    }
    Check(CanUseBound(Bound::Exact, 0, -10, 10) && CanUseBound(Bound::Lower, 10, -10, 10) &&
          CanUseBound(Bound::Lower, 11, -10, 10) && !CanUseBound(Bound::Lower, 9, -10, 10) &&
          CanUseBound(Bound::Upper, -10, -10, 10) && CanUseBound(Bound::Upper, -11, -10, 10) &&
          !CanUseBound(Bound::Upper, -9, -10, 10), "exact, inclusive lower and inclusive upper bounds");
}
}

int main() {
    static_assert(std::is_trivially_copyable<TtEntry>::value && std::is_standard_layout<TtEntry>::value);
    CheckReplacement();
    CheckFillAndSample<3>();
    CheckFillAndSample<256>();
    CheckFillAndSample<384>();
    CheckFillAndSample<512>();
    CheckFillAndSample<1001>();
    CheckScoresAndBounds();
    CheckMateThreatDomains();
    std::puts("Rust TT tests passed");
}
