#include "../../src/classic_chess_fen.hpp"
#include "../../src/classic_chess_rust_endgame.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
using namespace litch_max::classic_chess::internal;

// The pinned Rust endgame::evaluate returns None for positions handled by NNUE.
constexpr int noConversion = 100000;

int Evaluate(const char* fen) {
    mcumax_struct state{};
    mcumax_position position{};
    if (!TryParseFen(fen, state) || !mcumax_position_import(&position, &state)) {
        std::fprintf(stderr, "Invalid fixture FEN %s\n", fen);
        std::exit(1);
    }
    int score = noConversion;
    const bool matched = TryRustLoneKing(position, score);
    if (matched == (score == noConversion)) {
        std::fprintf(stderr, "Invalid match flag or modified fallback score for %s\n", fen);
        std::exit(1);
    }
    return score;
}

// Exact centipawns returned by the pinned original Rust evaluator. Include
// statics for three knights and a capturable queen, where adjudication matters.
struct Case { const char* fen; int score; };
constexpr Case cases[] = {
    {"8/8/8/4k3/8/8/8/4K3 w - - 0 1", 0},
    {"8/8/8/4k3/8/8/8/1N2K3 w - - 0 1", 0},
    {"8/8/8/4k3/8/8/8/1NN1K3 w - - 0 1", 0},
    {"8/8/8/4k3/8/8/8/NNN1K3 w - - 0 1", 0},
    {"8/8/8/4k3/8/8/8/2B1K3 w - - 0 1", 0},
    {"8/8/8/4k3/8/4B3/8/2B1K3 w - - 0 1", 0},
    {"8/8/8/4k3/8/8/8/2B1KB2 w - - 0 1", 2760},
    {"8/8/8/4k3/8/8/8/R3K3 w - - 0 1", 2600},
    {"8/8/8/4k3/8/8/8/R3K3 b - - 0 1", -2600},
    {"4k3/8/8/8/8/8/8/R3K3 w - - 0 1", 2630},
    {"7K/8/8/8/8/5k2/4Q3/8 b - - 0 1", -3010},
    {"8/8/8/8/8/2K5/8/k1B1N3 w - - 0 1", 3370},
    {"k7/8/2K5/8/8/8/8/2B1N3 w - - 0 1", 3090},
    {"k7/8/8/2K5/8/8/8/1B2N3 w - - 0 1", 3360},
    {"7k/8/8/5K2/8/8/8/1B2N3 w - - 0 1", 3080},
    {"8/8/8/4k3/8/4B3/8/1NB1K3 w - - 0 1", 3400},
    {"8/8/8/4k3/8/8/8/1NB1KB2 b - - 0 1", -3080},
    {"8/8/8/4k3/8/8/8/1NB1KBRQ w - - 0 1", 4480},
    {"r3k3/8/8/8/4K3/8/8/8 b - - 0 1", 2600},
    {"2b1kb2/8/8/8/4K3/8/8/8 w - - 0 1", -2760},
    {"1n2k3/8/8/8/4K3/8/8/8 b - - 0 1", 0},
    {"2b1kn2/8/8/8/4K3/8/8/8 w - - 0 1", -3070},
    {"8/8/8/4k3/8/8/4P3/R3K3 w - - 0 1", noConversion},
    {"8/8/8/4k3/8/2p5/8/R3K3 b - - 0 1", noConversion},
    {"r3k3/8/8/8/4K3/8/8/7R w - - 0 1", noConversion},
    {"2b1k3/8/8/8/4K3/8/8/7B w - - 0 1", noConversion},
    {"rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1", noConversion},
};
}

int main(int argc, char** argv) {
    if (argc == 2 && std::strcmp(argv[1], "--score") == 0) {
        char fen[256];
        while (std::fgets(fen, sizeof(fen), stdin)) {
            fen[std::strcspn(fen, "\r\n")] = '\0';
            const int score = Evaluate(fen);
            if (score == noConversion) std::puts("none");
            else std::printf("%d\n", score);
        }
        return std::ferror(stdin) ? 1 : 0;
    }
    if (argc != 1) return 2;
    for (const auto& sample : cases) {
        const int score = Evaluate(sample.fen);
        if (score != sample.score) {
            std::fprintf(stderr, "%s: expected %d, got %d\n", sample.fen, sample.score, score);
            return 1;
        }
    }
}
