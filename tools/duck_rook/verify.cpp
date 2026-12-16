#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "../../src/duck_chess_rules_internal.hpp"
#include "../../src/duck_rook_rank.hpp"
#include "litch_max/chess_notation.hpp"
#include "litch_max/duck_chess_search.hpp"

namespace {
using namespace litch_max;
using namespace litch_max::duck_chess_rules_internal;
using litch_max::duck_chess_search_internal::RookWinRank;

struct Counts {
    uint64_t layouts = 0;
    uint64_t uncertified = 0;
    uint64_t duckCases = 0;
    uint64_t rankOneCases = 0;
    uint64_t publicCalls = 0;
    uint64_t digest = 14695981039346656037ULL;
};

uint8_t ChebyshevDistance(const uint8_t a, const uint8_t b) {
    return static_cast<uint8_t>(std::max(std::abs(int(a / 8U) - int(b / 8U)),
                                        std::abs(int(a % 8U) - int(b % 8U))));
}

bool MakePosition(const uint8_t attackerKing, const uint8_t rook,
                  const uint8_t defenderKing, const bool whiteAttacker,
                  DuckPosition& out) {
    out = DuckPosition{};
    out.board[attackerKing] = whiteAttacker ? 'K' : 'k';
    out.board[rook] = whiteAttacker ? 'R' : 'r';
    out.board[defenderKing] = whiteAttacker ? 'k' : 'K';
    out.sideToMove = whiteAttacker ? SideToMove::White : SideToMove::Black;
    return true;
}

bool HasWinningWitness(const uint8_t king, const uint8_t rook,
                       const uint8_t defender, const uint8_t oldDuck,
                       const uint8_t rootRank) {
    DuckPosition root{};
    MakePosition(king, rook, defender, true, root);
    for (const uint8_t from : {king, rook}) {
        uint64_t moves = GenerateDestinations(root, oldDuck, from);
        while (moves != 0U) {
            const uint8_t to = static_cast<uint8_t>(__builtin_ctzll(moves));
            moves &= moves - 1U;
            ParsedUciMove move{};
            move.fromSquare = from;
            move.toSquare = to;
            DuckPosition afterChess = root;
            MoveCapture capture{};
            if (!ApplyMove(afterChess, oldDuck, move, capture)) continue;
            if (capture.piece == 'k') return true;

            const uint8_t nextKing = from == king ? to : king;
            const uint8_t nextRook = from == rook ? to : rook;
            for (uint8_t newDuck = 0; newDuck < 64U; ++newDuck) {
                if (newDuck == oldDuck || afterChess.board[newDuck] != '\0') continue;
                uint64_t replies = GenerateDestinations(afterChess, newDuck, defender);
                if (replies == 0U) continue; // Fowling awards the defender a win.
                bool allRepliesLose = true;
                while (replies != 0U) {
                    const uint8_t reply = static_cast<uint8_t>(__builtin_ctzll(replies));
                    replies &= replies - 1U;
                    if (reply == nextKing) {
                        allRepliesLose = false;
                        break;
                    }
                    const uint8_t childRank = reply == nextRook
                        ? (ChebyshevDistance(nextKing, nextRook) == 1U ? 1U : 0U)
                        : RookWinRank(nextKing, nextRook, reply);
                    if (childRank == 0U || childRank >= rootRank) {
                        allRepliesLose = false;
                        break;
                    }
                }
                if (allRepliesLose) return true;
            }
        }
    }
    return false;
}

bool RankOneIsImmediate(const uint8_t king, const uint8_t rook,
                        const uint8_t defender, const uint8_t duck) {
    DuckPosition root{};
    MakePosition(king, rook, defender, true, root);
    for (const uint8_t from : {king, rook}) {
        uint64_t moves = GenerateDestinations(root, duck, from);
        while (moves != 0U) {
            const uint8_t to = static_cast<uint8_t>(__builtin_ctzll(moves));
            moves &= moves - 1U;
            ParsedUciMove move{};
            move.fromSquare = from;
            move.toSquare = to;
            DuckPosition after = root;
            MoveCapture capture{};
            if (ApplyMove(after, duck, move, capture) && capture.piece == 'k') return true;
        }
    }
    return false;
}

bool RunExhaustive(Counts& counts) {
    for (uint8_t defender = 0; defender < 64U; ++defender) {
        for (uint8_t king = 0; king < 64U; ++king) {
            for (uint8_t rook = 0; rook < 64U; ++rook) {
                if (king == rook || king == defender || rook == defender) continue;
                const uint8_t rank = RookWinRank(king, rook, defender);
                if (rank == 0U) {
                    ++counts.uncertified;
                    continue;
                }
                ++counts.layouts;
                for (uint8_t duck = 0; duck < 64U; ++duck) {
                    if (duck == king || duck == rook || duck == defender) continue;
                    ++counts.duckCases;
                    if (rank == 1U) {
                        ++counts.rankOneCases;
                        if (!RankOneIsImmediate(king, rook, defender, duck)) {
                            std::fprintf(stderr, "rank-1 lacks immediate capture: K=%u R=%u k=%u d=%u\n",
                                         king, rook, defender, duck);
                            return false;
                        }
                    }
                    if (!HasWinningWitness(king, rook, defender, duck, rank)) {
                        std::fprintf(stderr, "no witness: K=%u R=%u k=%u d=%u rank=%u\n",
                                     king, rook, defender, duck, rank);
                        return false;
                    }
                    const uint64_t item = (((uint64_t(king) * 64U + rook) * 64U + defender) * 64U + duck);
                    counts.digest = (counts.digest ^ item) * 1099511628211ULL;
                }
            }
        }
    }
    if (counts.layouts != 249984U || counts.uncertified != 0U ||
        counts.duckCases != 15249024U || counts.rankOneCases == 0U) {
        std::fprintf(stderr, "coverage mismatch: layouts=%llu zero=%llu ducks=%llu rank1=%llu\n",
                     (unsigned long long)counts.layouts,
                     (unsigned long long)counts.uncertified,
                     (unsigned long long)counts.duckCases,
                     (unsigned long long)counts.rankOneCases);
        return false;
    }
    return true;
}

bool BuildFen(const uint8_t king, const uint8_t rook, const uint8_t defender,
              const bool whiteAttacker, DuckChessFen& fen) {
    DuckPosition position{};
    MakePosition(king, rook, defender, whiteAttacker, position);
    return duck_chess_rules_internal::BuildFen(position, fen);
}

bool CheckPublicSample(const uint8_t king, const uint8_t rook,
                       const uint8_t defender, const uint8_t duck,
                       const uint8_t expectedRank, const bool whiteAttacker,
                       Counts& counts) {
    DuckChessFen fen{};
    if (!BuildFen(king, rook, defender, whiteAttacker, fen)) return false;
    DuckChessSearchConfig config{};
    config.continuousAnalysis = true;
    config.maxNodes = 0U;
    DuckChessTurn turn{};
    DuckChessSearchStats stats{};
    if (!FindBestDuckChessTurn(fen.CStr(), duck, config, turn, stats) || !stats.completed) {
        std::fprintf(stderr, "public search incomplete at rank %u color=%u\n", expectedRank, whiteAttacker);
        return false;
    }
    ++counts.publicCalls;

    ParsedUciMove move{};
    if (!TryParseUciMove(turn.chessMove.CStr(), move)) return false;
    DuckPosition afterChess{};
    ParseDuckPosition(fen.CStr(), afterChess);
    MoveCapture capture{};
    if (!ApplyMove(afterChess, duck, move, capture)) {
        std::fprintf(stderr, "illegal public move at rank %u\n", expectedRank);
        return false;
    }
    const char enemyKing = whiteAttacker ? 'k' : 'K';
    if (turn.capturedKing) {
        if (capture.piece != enemyKing || turn.duckDestination != DUCK_CHESS_INVALID_SQUARE) {
            std::fprintf(stderr, "bad king-capture result at rank %u\n", expectedRank);
            return false;
        }
        return true;
    }
    if (expectedRank == 1U) {
        std::fprintf(stderr, "rank-1 policy did not capture immediately\n");
        return false;
    }
    if (capture.piece != '\0' || turn.duckDestination >= 64U ||
        turn.duckDestination == duck || !IsValidDuck(afterChess, turn.duckDestination)) {
        std::fprintf(stderr, "invalid Duck result at rank %u\n", expectedRank);
        return false;
    }
    const uint8_t nextKing = move.fromSquare == king ? move.toSquare : king;
    const uint8_t nextRook = move.fromSquare == rook ? move.toSquare : rook;
    uint64_t replies = GenerateDestinations(afterChess, turn.duckDestination, defender);
    if (replies == 0U) {
        std::fprintf(stderr, "public move fowls defender at rank %u\n", expectedRank);
        return false;
    }
    while (replies != 0U) {
        const uint8_t reply = static_cast<uint8_t>(__builtin_ctzll(replies));
        replies &= replies - 1U;
        if (reply == nextKing) {
            std::fprintf(stderr, "attacking king capturable at rank %u\n", expectedRank);
            return false;
        }
        const uint8_t childRank = reply == nextRook
            ? (ChebyshevDistance(nextKing, nextRook) == 1U ? 1U : 0U)
            : RookWinRank(nextKing, nextRook, reply);
        if (childRank == 0U || childRank >= expectedRank) {
            std::fprintf(stderr, "public reply fails descent at root %u child %u\n",
                         expectedRank, childRank);
            return false;
        }
    }
    return true;
}

bool RunPublicSamples(Counts& counts) {
    for (uint8_t rank = 1; rank <= 27U; ++rank) {
        bool found = false;
        uint8_t king = 0, rook = 0, defender = 0;
        for (uint8_t l = 0; l < 64U && !found; ++l) {
            for (uint8_t a = 0; a < 64U && !found; ++a) {
                for (uint8_t r = 0; r < 64U && !found; ++r) {
                    if (a == r || a == l || r == l || RookWinRank(a, r, l) != rank) continue;
                    king = a; rook = r; defender = l; found = true;
                }
            }
        }
        if (!found) {
            std::fprintf(stderr, "no layout for rank %u\n", rank);
            return false;
        }
        uint8_t duck = static_cast<uint8_t>((king + rook + defender + 17U) % 64U);
        while (duck == king || duck == rook || duck == defender) duck = static_cast<uint8_t>((duck + 1U) % 64U);
        for (const bool white : {true, false}) {
            if (!CheckPublicSample(king, rook, defender, duck, rank, white, counts)) return false;
        }
    }
    if (counts.publicCalls != 54U) {
        std::fprintf(stderr, "expected 54 public calls, got %llu\n",
                     (unsigned long long)counts.publicCalls);
        return false;
    }
    return true;
}
} // namespace

int main(const int argc, char** argv) {
    const bool exhaustive = argc == 2 && std::strcmp(argv[1], "--exhaustive") == 0;
    if (argc > 2 || (argc == 2 && !exhaustive)) {
        std::fprintf(stderr, "usage: %s [--exhaustive]\n", argv[0]);
        return EXIT_FAILURE;
    }
    Counts counts{};
    if (!RunPublicSamples(counts)) return EXIT_FAILURE;
    if (exhaustive && !RunExhaustive(counts)) return EXIT_FAILURE;
    std::printf("public_calls=%llu", (unsigned long long)counts.publicCalls);
    if (exhaustive) {
        std::printf(" layouts=%llu uncertified=%llu duck_cases=%llu rank1_cases=%llu digest=%016llx",
                    (unsigned long long)counts.layouts,
                    (unsigned long long)counts.uncertified,
                    (unsigned long long)counts.duckCases,
                    (unsigned long long)counts.rankOneCases,
                    (unsigned long long)counts.digest);
    }
    std::printf("\n");
    return EXIT_SUCCESS;
}
