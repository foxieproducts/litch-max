#include <algorithm>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <limits>
#include <sstream>
#include <string>

#include "classic_chess_nnue.hpp"
#include "litch_max/classic_game.hpp"

namespace {
using litch_max::classic_chess::internal::NnueAccumulator;

void HashLanes(const NnueAccumulator& acc, uint64_t& hash) {
    constexpr uint64_t prime = UINT64_C(1099511628211);
    for (const auto& perspective : acc.lanes) {
        for (const int16_t value : perspective) {
            const auto bits = static_cast<uint16_t>(value);
            hash = (hash ^ (bits & 255U)) * prime;
            hash = (hash ^ (bits >> 8U)) * prime;
        }
    }
}

bool ClippingEdge(unsigned count, int white, int black) {
    NnueAccumulator acc{};
    std::fill_n(acc.lanes[0], 128, std::numeric_limits<int16_t>::min());
    std::fill_n(acc.lanes[1], 128, std::numeric_limits<int16_t>::max());
    auto matches = [&](unsigned material) {
        acc.pieceCount = static_cast<uint8_t>(material);
        return acc.Evaluate(MCUMAX_BOARD_WHITE) == white && acc.Evaluate(MCUMAX_BOARD_BLACK) == black;
    };
    if (!matches(count)) return false;
    // The C++ board-setup path extends the outer buckets to unusual material counts.
    if (count == 2 && !matches(0)) return false;
    if (count == 30 && !matches(64)) return false;
    return true;
}

bool CheckFixture(std::istream& input) {
    litch_max::ClassicGame game;
    unsigned total = 0, ply = 0, lines = 0, clippingCases = 0;
    unsigned coverage[2][8]{};
    std::string line;
    while (std::getline(input, line)) {
        ++lines;
        if (line.empty() || line.front() == '#') continue;
        if (line.compare(0, 4, "fen ") == 0) {
            if (!game.SetFen(line.c_str() + 4)) {
                std::cerr << "Invalid FEN in fixture line " << lines << ": " << line << '\n';
                return false;
            }
            ply = 0;
            continue;
        }
        std::istringstream row(line);
        if (line.compare(0, 5, "clip ") == 0) {
            std::string label;
            unsigned count;
            int white, black;
            if (!(row >> label >> count >> white >> black) || !ClippingEdge(count, white, black)) {
                std::cerr << "Clipping mismatch in " << line << '\n';
                return false;
            }
            ++clippingCases;
            continue;
        }
        uint64_t expectedHash;
        if (!(row >> std::hex >> expectedHash >> std::dec)) return false;
        uint64_t hash = UINT64_C(14695981039346656037);
        unsigned steps = 0;
        std::string move;
        while (row >> move) {
            int expected;
            if (!(row >> expected) || (move == "root") != (ply == 0) ||
                (ply != 0 && !game.ApplyUciMove(move.c_str()))) {
                std::cerr << "Invalid move or score at line " << lines << " ply " << ply << ": " << move << '\n';
                return false;
            }
            litch_max::ClassicPosition pos{};
            if (!game.Import(pos)) return false;
            NnueAccumulator acc{};
            acc.Reset(pos);
            const int score = acc.Evaluate(pos.side);
            if (score != expected || acc.pieceCount < 2 || acc.pieceCount > 32) {
                char fen[128]{};
                game.GetFen(fen, sizeof(fen));
                std::cerr << fen << " after " << move << " (line " << lines << ", ply " << ply
                          << "): expected " << expected << " got " << score
                          << ", pieces " << unsigned(acc.pieceCount) << '\n';
                return false;
            }
            ++coverage[pos.side == MCUMAX_BOARD_WHITE ? 0 : 1][(acc.pieceCount - 2) / 4];
            HashLanes(acc, hash);
            ++steps;
            ++ply;
            ++total;
        }
        if (steps == 0 || steps > 16 || hash != expectedHash) {
            std::cerr << "Accumulator mismatch at fixture line " << lines << " through ply " << ply
                      << ". Expected " << std::hex << expectedHash << ", got " << hash << '\n';
            return false;
        }
    }
    if (!input.eof() || total != 6074 || clippingCases != 8) return false;
    for (const auto& counts : coverage) {
        for (const unsigned count : counts) if (count < 30) return false;
    }
    std::cout << total << " exact side-to-move scores, both perspectives and eight material buckets\n";
    return true;
}
} // namespace

int main(int argc, char** argv) {
    if (argc != 2) return 1;
    std::ifstream input(argv[1]);
    return input && CheckFixture(input) ? 0 : 1;
}
