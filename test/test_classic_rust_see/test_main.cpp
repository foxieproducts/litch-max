#include <cstdio>
#include <cstring>
#include <iostream>
#include <sstream>
#include <string>

#include "../../src/classic_chess_rust_see.hpp"
#include "litch_max/chess_notation.hpp"
#include "litch_max/classic_game.hpp"

namespace {
using litch_max::classic_chess::internal::RustStaticExchange;

struct Case { const char* fen; const char* uci; int score; };
constexpr Case cases[] = {
    {"4k3/8/8/3p4/4P3/8/8/4K3 w - - 0 1", "e4d5", 100},
    {"4k3/8/2p5/3p4/8/8/8/3QK3 w - - 0 1", "d1d5", -800},
    {"4k3/8/8/3r4/8/8/3R4/3RK3 w - - 0 1", "d2d5", 500},
    {"4k3/8/2p5/3p4/8/4N3/8/3RK3 w - - 0 1", "e3d5", -120},
    // Revealed queens tie in nominal value. Using a8-first 0x88 ordering
    // instead of Rust's a1-first bit order incorrectly scores this as +100.
    {"7k/b2R4/3Q4/2Q5/1rQp4/4qN2/8/K7 w - - 0 1", "f3d4", -220},
    // The pawn removed en passant can open a recapture on the target.
    {"4k3/8/8/3pP3/3r4/8/8/4K3 w - d6 0 1", "e5d6", 0},
    {"4k3/8/8/3pP3/8/8/8/4K3 w - d6 0 1", "e5d6", 100},
    {"4k3/8/8/3R4/3Pp3/8/8/4K3 b - d3 0 1", "e4d3", 0},
    // A recapturing king can take an undefended piece only.
    {"8/8/3k4/3p4/8/8/8/3QK3 w - - 0 1", "d1d5", -800},
    {"8/8/3k4/3p4/8/5Q2/8/3RK3 w - - 0 1", "f3d5", 100},
    {"8/8/4k3/3p4/8/8/8/3QK3 w - - 0 1", "d1d5", -800},
    {"8/8/4k3/3p4/8/1B6/8/3QK3 w - - 0 1", "d1d5", 100},
    {"4k3/8/8/8/8/8/8/R3K2R w KQ - 0 1", "e1g1", 0},
    {"8/4P3/8/8/8/8/k7/4K3 w - - 0 1", "e7e8q", 800},
    {"8/4P3/8/8/8/8/k7/4K3 w - - 0 1", "e7e8r", 400},
    {"8/4P3/8/8/8/8/k7/4K3 w - - 0 1", "e7e8b", 230},
    {"8/4P3/8/8/8/8/k7/4K3 w - - 0 1", "e7e8n", 220},
    {"r6k/1P6/8/8/8/8/8/4K3 w - - 0 1", "b7a8q", 500},
    {"r6k/1P6/8/8/8/8/1K6/r7 w - - 0 1", "b7a8n", 180},
    {"r6k/1P6/8/8/8/8/1K6/r7 w - - 0 1", "b7a8q", -400},
};

uint8_t Square88(const uint8_t square) {
    return static_cast<uint8_t>((square / 8U) * 16U + square % 8U);
}

uint8_t Promotion(const char piece) {
    switch (piece) {
        case 'q': return MCUMAX_QUEEN;
        case 'r': return MCUMAX_ROOK;
        case 'b': return MCUMAX_BISHOP;
        case 'n': return MCUMAX_KNIGHT;
        default: return 0U;
    }
}

bool Compare(const std::string& fen, const std::string& uci, const int expected) {
    litch_max::ClassicGame game;
    mcumax_position position{};
    litch_max::ParsedUciMove parsed;
    if (!game.SetFen(fen.c_str()) || !game.Import(position) ||
        !litch_max::TryParseUciMove(uci.c_str(), parsed)) return false;
    const mcumax_position_move move{Square88(parsed.fromSquare), Square88(parsed.toSquare),
                                     Promotion(parsed.promotionSuffixLower)};
    mcumax_position_undo undo{};
    if (!mcumax_position_make(&position, move, &undo)) return false;
    mcumax_position_unmake(&position, &undo);
    const int actual = RustStaticExchange(position, move);
    if (actual == expected) return true;
    std::cerr << fen << " " << uci << ": Rust " << expected << ", C++ " << actual << '\n';
    return false;
}
} // namespace

int main(int argc, char** argv) {
    if (argc == 2 && std::strcmp(argv[1], "--cases") == 0) {
        for (const auto& item : cases) std::cout << item.fen << '\t' << item.uci << '\n';
        return 0;
    }
    if (argc == 2 && std::strcmp(argv[1], "--verify") == 0) {
        std::string line;
        unsigned checked = 0;
        while (std::getline(std::cin, line)) {
            std::istringstream row(line);
            std::string fen, uci;
            int score = 0;
            if (!std::getline(row, fen, '\t') || !std::getline(row, uci, '\t') ||
                !(row >> score) || !Compare(fen, uci, score)) {
                std::cerr << "Failed Rust comparison: " << line << '\n';
                return 1;
            }
            ++checked;
        }
        std::cout << "Rust/C++ SEE comparisons: " << checked << '\n';
        return checked >= 10000U ? 0 : 1;
    }
    for (const auto& item : cases) {
        if (!Compare(item.fen, item.uci, item.score)) {
            std::cerr << "Failed fixture: " << item.fen << " " << item.uci << '\n';
            return 1;
        }
    }
    return 0;
}
