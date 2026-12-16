#include "duck_chess_search_workspace.hpp"
#include "duck_rook_rank.hpp"

#include <algorithm>
#include <limits>
#include <new>
#include <type_traits>

namespace litch_max::duck_chess_search_internal {
namespace {
using duck_chess_rules_internal::DuckPosition;
using duck_chess_rules_internal::GenerateDestinations;
using duck_chess_rules_internal::LowerPiece;
constexpr char PROMOTIONS[]{'q', 'r', 'b', 'n'};

bool Same(const CompoundMove& left, const CompoundMove& right) {
    return left.from == right.from && left.to == right.to &&
        left.promotion == right.promotion && left.duck == right.duck;
}

uint32_t TieKey(uint32_t seed, const CompoundMove& move) {
    uint32_t value = seed ^ 0x9E3779B9U;
    value ^= static_cast<uint32_t>(move.from) * 0x85EBCA6BU;
    value ^= static_cast<uint32_t>(move.to) * 0xC2B2AE35U;
    value ^= static_cast<uint32_t>(move.duck) * 0x27D4EB2FU;
    return value ^ (value >> 16U);
}

bool LoadMove(Frame& frame, const CompoundMove& move) {
    frame.afterChess = frame.position;
    ParsedUciMove parsed;
    parsed.fromSquare = move.from;
    parsed.toSquare = move.to;
    parsed.hasPromotion = move.promotion != '\0';
    parsed.promotionSuffixLower = move.promotion;
    duck_chess_rules_internal::MoveCapture capture;
    if (!duck_chess_rules_internal::ApplyMove(frame.afterChess, frame.duck, parsed, capture)) return false;
    frame.leafPiecesPrepared = false;
    frame.candidate = move;
    frame.candidate.capturedKing = LowerPiece(capture.piece) == 'k';
    if (frame.candidate.capturedKing) frame.candidate.duck = DUCK_CHESS_INVALID_SQUARE;
    return true;
}

bool FormatTurn(const CompoundMove& move, const int32_t score, DuckChessTurn& turn) {
    if (!TryFormatUciMove(move.from, move.to, move.promotion, turn.chessMove)) return false;
    turn.duckDestination = move.duck;
    turn.capturedKing = move.capturedKing;
    turn.score = score;
    return true;
}

void Publish(const DuckChessSearchConfig& config, const CompoundMove& move, uint8_t depth,
             const int32_t score, const SideToMove side, const uint32_t nodes) {
    ThinkCandidate candidate;
    candidate.fromSquare = move.from;
    candidate.toSquare = move.to;
    candidate.promotion = move.promotion;
    candidate.duckDestination = move.duck;
    candidate.isDuck = true;
    candidate.capturedKing = move.capturedKing;
    candidate.completedDepth = depth;
    candidate.rootKind = ThinkRootKind::DuckCompound;
    candidate.score = score;
    candidate.scoreValid = true;
    candidate.scoreUnits = ThinkScoreUnits::DuckPawn1000;
    candidate.scorePerspective = side;
    candidate.completedNodes = nodes;
    config.candidateObserver.RootCompleted(candidate);
    config.candidateObserver.Publish(candidate);
}

int32_t PieceValue(const char piece) {
    switch (LowerPiece(piece)) {
        case 'p': return 100;
        case 'n': return 320;
        case 'b': return 330;
        case 'r': return 500;
        case 'q': return 900;
        default: return 0;
    }
}

struct SideAnalysis {
    uint16_t moves = 0U;
    int32_t bestCapture = 0;
    bool kingCapture = false;
};

// A chess move fixes the pieces and material for every subsequent choice of
// blocker. The blocker still participates in the complete legal-move query.
struct Pieces {
    uint64_t occupied[2]{};
    int32_t whiteMaterial = 0;
    uint8_t king[2]{64U, 64U};
    uint8_t rook[2]{64U, 64U};
    uint8_t loneSide = 2U;
    bool loneRookEnding = false;
    bool rookSafe = false;
    uint8_t edgeDistance = 0U;
    uint8_t inwardMask = 0U;
    // Each potential king step has either no required interposition (64),
    // one required square, or no possible interposition (65).
    uint8_t escapeTo[8]{};
    uint8_t shield[8]{};
    uint8_t escapeCount = 0U;
};

constexpr uint8_t ANY_SHIELD = 64U;
constexpr uint8_t NO_SHIELD = 65U;
constexpr uint8_t MULTIPLE_SHIELDS = 66U;

int Distance(uint8_t a, uint8_t b) {
    const int r = static_cast<int>(a / 8U) - static_cast<int>(b / 8U);
    const int f = static_cast<int>(a % 8U) - static_cast<int>(b % 8U);
    return std::max(r < 0 ? -r : r, f < 0 ? -f : f);
}

// Compute the Duck square needed to protect a king after a hypothetical
// step. The old Duck must move, the king's origin is vacated, and a captured
// attacker is removed. Distinct attack rays cannot share a blocking square.
uint8_t RequiredShield(const DuckPosition& p, uint8_t from, uint8_t to, bool white) {
    const int row = to / 8U, col = to % 8U;
    const auto at = [&](int r, int f) -> char {
        if (r < 0 || r >= 8 || f < 0 || f >= 8) return '\0';
        const int s = r * 8 + f;
        return s == from ? '\0' : p.board[s];
    };
    // Called only for supported slider endings against a lone king.
    uint8_t required = ANY_SHIELD;
    for (int dr = -1; dr <= 1; ++dr) for (int df = -1; df <= 1; ++df) {
        if (dr == 0 && df == 0) continue;
        int r = row + dr, f = col + df, between = 0;
        uint8_t sole = 64U;
        while (r >= 0 && r < 8 && f >= 0 && f < 8) {
            const char piece = at(r, f);
            if (piece != '\0') {
                const char lower = LowerPiece(piece);
                const bool enemy = duck_chess_rules_internal::IsWhitePiece(piece) != white;
                const bool attacks = enemy && (lower == 'q' ||
                    (lower == 'r' && (dr == 0 || df == 0)) ||
                    (lower == 'b' && dr != 0 && df != 0) || (lower == 'k' && between == 0));
                if (attacks) {
                    if (between == 0 || required != ANY_SHIELD) return NO_SHIELD;
                    // 66 means multiple interposition choices, and also marks
                    // an existing ray for the distinct-ray check below.
                    required = between == 1 ? sole : MULTIPLE_SHIELDS;
                }
                break;
            }
            sole = static_cast<uint8_t>(r * 8 + f);
            ++between; r += dr; f += df;
        }
    }
    return required;
}

Pieces PreparePieces(const DuckPosition& position) {
    Pieces pieces;
    unsigned counts[2]{}, rooks[2]{}, queens[2]{}, bishops[2]{};
    uint64_t square = 1;
    for (unsigned index = 0; index < 64; ++index) {
        const char piece = position.board[index];
        if (piece != '\0') {
            const bool white = duck_chess_rules_internal::IsWhitePiece(piece);
            const unsigned side = white ? 0U : 1U;
            ++counts[side];
            switch (LowerPiece(piece)) {
                case 'k': pieces.king[side] = static_cast<uint8_t>(index); break;
                case 'r': ++rooks[side]; pieces.rook[side] = static_cast<uint8_t>(index); break;
                case 'q': ++queens[side]; break;
                case 'b': ++bishops[side]; break;
                default: break;
            }
            pieces.occupied[white ? 0 : 1] |= square;
            const int32_t worth = PieceValue(piece);
            pieces.whiteMaterial += white ? worth : -worth;
        }
        square <<= 1U;
    }
    for (unsigned side = 0; side < 2; ++side) {
        const unsigned enemy = 1U - side;
        const bool supported = (counts[enemy] == 2 && (rooks[enemy] == 1 || queens[enemy] == 1 || bishops[enemy] == 1)) ||
            (counts[enemy] == 3 && (rooks[enemy] == 2 || (rooks[enemy] == 1 && bishops[enemy] == 1))) ||
            (counts[enemy] == 4 && rooks[enemy] == 2 && bishops[enemy] == 1);
        if (counts[side] != 1 || pieces.king[side] >= 64 || pieces.king[enemy] >= 64 || !supported) continue;
        pieces.loneSide = static_cast<uint8_t>(side);
        pieces.loneRookEnding = counts[enemy] == 2U && rooks[enemy] == 1U;
        const uint8_t from = pieces.king[side];
        const int row = from / 8, col = from % 8;
        pieces.edgeDistance = static_cast<uint8_t>(std::min(std::min(row, 7-row), std::min(col, 7-col)));
        if (pieces.loneRookEnding) {
            const uint8_t rook = pieces.rook[enemy];
            const bool capturable = Distance(from, rook) == 1;
            const bool defended = Distance(pieces.king[enemy], rook) == 1;
            pieces.rookSafe = !capturable || defended;
        }
        for (int dr = -1; dr <= 1; ++dr) for (int df = -1; df <= 1; ++df) {
            const int r = row + dr, f = col + df;
            if ((dr == 0 && df == 0) || r < 0 || r >= 8 || f < 0 || f >= 8) continue;
            const auto to = static_cast<uint8_t>(r * 8 + f);
            const uint8_t shield = position.board[to] == (side == 0 ? 'k' : 'K')
                ? ANY_SHIELD : RequiredShield(position, from, to, side == 0);
            if (shield == NO_SHIELD) continue;
            const int nextEdge = std::min(std::min(r, 7-r), std::min(f, 7-f));
            pieces.escapeTo[pieces.escapeCount] = to;
            pieces.shield[pieces.escapeCount++] = shield;
            if (nextEdge > pieces.edgeDistance)
                pieces.inwardMask |= static_cast<uint8_t>(1U << (pieces.escapeCount - 1U));
        }
    }
    return pieces;
}

// The precomputed steps are independent of Duck placement. A sole blocking
// square is unavailable when it is the old Duck square.
int EscapeCount(const Pieces& pieces, uint8_t duck) {
    int escapes = 0;
    for (unsigned i = 0; i < pieces.escapeCount; ++i) {
        if (pieces.escapeTo[i] != duck && pieces.shield[i] != duck) ++escapes;
    }
    return escapes;
}

int EndgamePressure(const Pieces& pieces, uint8_t duck) {
    const unsigned side = pieces.loneSide;
    const uint8_t king = pieces.king[side];
    const int row = king / 8, col = king % 8;
    const int edge = std::min(std::min(row, 7 - row), std::min(col, 7 - col));
    const int corner = std::min(row, 7 - row) + std::min(col, 7 - col);
    const int approach = Distance(king, pieces.king[1U - side]);
    const int escapes = EscapeCount(pieces, duck);
    int pressure = 140 * (3 - edge) + 40 * (6 - corner) + 90 * (8 - escapes) +
        45 * (7 - approach) - (approach == 1 ? 600 : 0);
    if (pieces.loneRookEnding) {
        unsigned inwardEscapes = 0;
        for (unsigned i = 0; i < pieces.escapeCount; ++i) {
            const uint8_t to = pieces.escapeTo[i];
            if (to == duck || pieces.shield[i] == duck) continue;
            inwardEscapes += (pieces.inwardMask & (1U << i)) != 0U;
        }
        // The rook's actual attack rays determine which inward king steps
        // survive mandatory Duck relocation. Reward the attacker for removing
        // those central escapes, not for a rook/king distance by itself.
        pressure -= static_cast<int>(inwardEscapes) * 110;
        if (pieces.rookSafe) {
            const int dr = row - static_cast<int>(pieces.king[1U - side] / 8U);
            const int df = col - static_cast<int>(pieces.king[1U - side] % 8U);
            const int ar = dr < 0 ? -dr : dr, af = df < 0 ? -df : df;
            const int manhattan = ar + af;
            pressure += 4 * (14 - manhattan);
            // A safe king two orthogonal steps away can cover the inward
            // squares while leaving the rook on its barrier.
            if (((ar == 2 && af == 0) || (ar == 0 && af == 2)) && pieces.edgeDistance > 0)
                pressure += 36;
        }
    }
    return pressure;
}

SideAnalysis Analyze(const DuckPosition& position, uint8_t duck, const Pieces& pieces) {
    SideAnalysis result;
    const char enemyKing = position.sideToMove == SideToMove::White ? 'k' : 'K';
    const unsigned side = static_cast<unsigned>(position.sideToMove);
    uint64_t sources = pieces.occupied[side];
    while (sources != 0U) {
        const auto from = static_cast<uint8_t>(__builtin_ctzll(sources));
        sources &= sources - 1U;
        uint64_t destinations = GenerateDestinations(position, duck, from);
        result.moves += static_cast<uint16_t>(__builtin_popcountll(destinations));
        destinations &= pieces.occupied[1U - side];
        while (destinations != 0ULL) {
            const uint8_t to = static_cast<uint8_t>(__builtin_ctzll(destinations));
            destinations &= destinations - 1ULL;
            result.kingCapture = result.kingCapture || position.board[to] == enemyKing;
            result.bestCapture = std::max(result.bestCapture, PieceValue(position.board[to]));
        }
    }
    return result;
}

int32_t Evaluate(const DuckPosition& position, uint8_t duck, const Pieces& pieces) {
    const auto current = Analyze(position, duck, pieces);
    // No-move wins and available king captures are real Duck terminal facts.
    if (current.moves == 0U || current.kingCapture) return WIN;
    auto opposite = position;
    opposite.sideToMove = position.sideToMove == SideToMove::White ? SideToMove::Black : SideToMove::White;
    const auto other = Analyze(opposite, duck, pieces);
    // At a lone king's turn, each legal step has been checked against every
    // possible fresh Duck square. No safe step means an immediate king
    // capture on the opponent's next turn. No-move wins were handled above.
    if (pieces.loneSide < 2U && static_cast<unsigned>(position.sideToMove) == pieces.loneSide &&
        EscapeCount(pieces, duck) == 0) return -WIN + 1;
    const int32_t material = position.sideToMove == SideToMove::White ? pieces.whiteMaterial : -pieces.whiteMaterial;
    int32_t score = material * 10 + current.moves * 3 - other.moves * 4 +
        current.bestCapture - other.bestCapture * 2 - (other.kingCapture ? (pieces.loneSide < 2U ? 180 : 10000) : 0);
    if (pieces.loneSide < 2U) {
        score += (static_cast<unsigned>(position.sideToMove) == pieces.loneSide ? -1 : 1) * EndgamePressure(pieces, duck);
    }
    return score;
}

// Keep terminal and proved next-capture scores outside the preference band.
constexpr int32_t REPEAT_COST = 100;
int32_t RepeatValue(int32_t raw) {
    if (raw <= -WIN + 1 || raw >= WIN - 1) return raw;
    return std::max(-WIN + 2, raw - REPEAT_COST);
}
// Greatest raw score whose adjusted value is <= the root alpha. The
// infinity sentinels and the two proof scores remain unchanged.
int32_t RepeatRawUpper(int32_t alpha) {
    if (alpha <= -WIN + 1 || alpha >= WIN - 1) return alpha;
    return std::min(WIN - 2, alpha + REPEAT_COST);
}

} // namespace

int CountSafeLoneKingEscapes(const DuckPosition& position, uint8_t duck) {
    const Pieces pieces = PreparePieces(position);
    return pieces.loneSide < 2U ? EscapeCount(pieces, duck) : -1;
}

bool InspectRookConfinement(const DuckPosition& position, uint8_t duck,
                            RookConfinementMetrics& out) {
    const Pieces pieces = PreparePieces(position);
    if (!pieces.loneRookEnding || duck >= 64U) return false;
    out = {};
    out.rookSafe = pieces.rookSafe;
    for (unsigned i = 0; i < pieces.escapeCount; ++i) {
        if (pieces.escapeTo[i] == duck || pieces.shield[i] == duck) continue;
        ++out.escapes;
        if ((pieces.inwardMask & (1U << i)) != 0U) ++out.inwardEscapes;
    }
    return true;
}

RootStatus InspectRoot(const DuckPosition& position, uint8_t duck,
                       const DuckChessSearchConfig& config, DuckChessTurn& outTurn,
                       DuckChessSearchStats& stats, DuckChessSearchCancelCallback cancel,
                       void* cancelContext) {
    bool haveMove = false;
    const char king = position.sideToMove == SideToMove::White ? 'k' : 'K';
    for (uint8_t from = 0U; from < 64U; ++from) {
        config.progressObserver.Publish(stats.nodesVisited);
        if (cancel != nullptr && cancel(cancelContext)) {
            stats.canceled = true;
            return RootStatus::Canceled;
        }
        uint64_t destinations = GenerateDestinations(position, duck, from);
        haveMove = haveMove || destinations != 0ULL;
        while (destinations != 0ULL) {
            const auto to = static_cast<uint8_t>(__builtin_ctzll(destinations));
            destinations &= destinations - 1ULL;
            if (position.board[to] != king) continue;
            const char piece = LowerPiece(position.board[from]);
            CompoundMove move{from, to, piece == 'p' && (to < 8U || to >= 56U) ? 'q' : '\0',
                              DUCK_CHESS_INVALID_SQUARE, true};
            if (!FormatTurn(move, WIN, outTurn)) return RootStatus::NoMoves;
            stats.nodesVisited = stats.candidateTurns = 1U;
            stats.completedDepth = 1U;
            stats.completed = true;
            config.progressObserver.Publish(stats.nodesVisited);
            Publish(config, move, 1U, outTurn.score, position.sideToMove, stats.nodesVisited);
            return RootStatus::KingCapture;
        }
    }
    if (!haveMove) stats.completed = true;
    return haveMove ? RootStatus::Ready : RootStatus::NoMoves;
}

void Frame::Begin(const DuckPosition& root, uint8_t blocker, uint8_t depth,
                  int32_t lower, int32_t upper, CompoundMove preference) {
    position = root;
    duck = blocker;
    remaining = depth;
    alpha = lower;
    beta = upper;
    score = -INFINITY_SCORE;
    preferred = preference;
    from = to = promotion = stage = 0U;
    nextDuck = 64U;
    fromLoaded = haveMove = haveBest = exhausted = preferredEmitted = false;
}

bool Frame::Next() {
    if (!preferredEmitted) {
        preferredEmitted = true;
        if (preferred.from < 64U && LoadMove(*this, preferred) &&
            (candidate.capturedKing || (preferred.duck < 64U && preferred.duck != duck &&
                                       afterChess.board[preferred.duck] == '\0'))) {
            haveMove = true;
            preferred = candidate; // Normalize a cached terminal turn to no-duck.
            return true;
        }
    }
    while (stage < 2U && !exhausted) {
        if (nextDuck < 64U) {
            candidate.duck = nextDuck++;
            if (candidate.duck == duck || afterChess.board[candidate.duck] != '\0' ||
                Same(candidate, preferred)) continue;
            return true;
        }
        if (from >= 64U) {
            ++stage;
            from = to = promotion = 0U;
            fromLoaded = false;
            continue;
        }
        if (!fromLoaded) {
            destinations = GenerateDestinations(position, duck, from);
            fromLoaded = true;
        }
        if (to >= 64U) {
            ++from;
            to = promotion = 0U;
            fromLoaded = false;
            continue;
        }
        if ((destinations & (1ULL << to)) == 0ULL) { ++to; continue; }
        const char piece = LowerPiece(position.board[from]);
        const bool promotes = piece == 'p' && (to < 8U || to >= 56U);
        const bool capture = position.board[to] != '\0' ||
            (piece == 'p' && (from % 8U) != (to % 8U));
        if ((capture || promotes) != (stage == 0U)) { ++to; continue; }
        const CompoundMove move{from, to, promotes ? PROMOTIONS[promotion] : '\0'};
        if (++promotion >= (promotes ? 4U : 1U)) { ++to; promotion = 0U; }
        if (!LoadMove(*this, move)) continue;
        haveMove = true;
        if (candidate.capturedKing) {
            if (!Same(candidate, preferred)) return true;
            continue;
        }
        nextDuck = 0U;
    }
    return false;
}

void Frame::Accept(int32_t value, uint32_t tie, bool exactRootTie) {
    if (!haveBest || value > score || (exactRootTie && value == score && tie < bestTie)) {
        score = value;
        best = candidate;
        bestTie = tie;
        haveBest = true;
    }
    alpha = std::max(alpha, value);
    exhausted = alpha >= beta;
}

void SearchState::BeginFrame(uint8_t ply, const DuckPosition& root, uint8_t duck,
                             uint8_t depth, int32_t alpha, int32_t beta, CompoundMove preferred) {
    uint64_t key = 1469598103934665603ULL;
    if (depth != 0U) {
        for (const auto piece : root.board) key = (key ^ static_cast<uint8_t>(piece)) * 1099511628211ULL;
        key = (key ^ static_cast<uint8_t>(root.sideToMove)) * 1099511628211ULL;
        key = (key ^ root.castlingRights) * 1099511628211ULL;
        key = (key ^ root.enPassantSquare) * 1099511628211ULL;
        const auto& entry = orderCache[key & (orderCache.size() - 1U)];
        if (preferred.from >= 64U && entry.key == key) preferred = entry.move;
    }
    // Intentionally share move ordering across different blocker positions.
    // No scores/bounds are cached. Next validates the compound choice against
    // the real blocker and still streams every other legal choice exactly once.
    frames[ply].Begin(root, duck, depth, alpha, beta, preferred);
    frames[ply].orderKey = key;
}

bool SearchState::Stopped() {
    config.progressObserver.Publish(stats->nodesVisited);
    if (cancel != nullptr && cancel(cancelContext)) stats->canceled = true;
    return stats->canceled || (config.maxNodes != 0U && stats->nodesVisited >= config.maxNodes);
}

namespace {
bool IsCleanRookEnding(const DuckPosition& p, uint8_t& attackerKing, uint8_t& rook,
                       uint8_t& loneKing) {
    if (p.castlingRights != 0U || p.enPassantSquare != DUCK_CHESS_INVALID_SQUARE) return false;
    uint8_t kings[2]{64U, 64U}, rooks[2]{64U, 64U};
    uint8_t kingCount[2]{}, rookCount[2]{}, otherCount[2]{};
    for (uint8_t square = 0U; square < 64U; ++square) {
        const char piece = p.board[square];
        if (piece == '\0') continue;
        const unsigned side = duck_chess_rules_internal::IsWhitePiece(piece) ? 0U : 1U;
        if (LowerPiece(piece) == 'k') { kings[side] = square; ++kingCount[side]; }
        else if (LowerPiece(piece) == 'r') { rooks[side] = square; ++rookCount[side]; }
        else ++otherCount[side];
    }
    for (unsigned side = 0; side < 2U; ++side) {
        if (kingCount[side] == 1U && rookCount[side] == 1U && otherCount[side] == 0U &&
            kingCount[1U-side] == 1U && rookCount[1U-side] == 0U && otherCount[1U-side] == 0U) {
            if (p.sideToMove != static_cast<SideToMove>(side)) return false;
            attackerKing = kings[side]; rook = rooks[side]; loneKing = kings[1U-side];
            return true;
        }
    }
    return false;
}

bool TryRookRankDescent(const DuckPosition& root, uint8_t duck,
                        const DuckChessSearchConfig& config, DuckChessTurn& out,
                        DuckChessSearchStats& stats, DuckChessSearchCancelCallback cancel,
                        void* cancelContext, Frame& rootFrame) {
    if (!(config.continuousAnalysis || config.difficulty >= 11U)) return false;
    // Reserve enough budget for the worst-case proof pass and an ordinary
    // shallow root if no certificate is found.
    if (config.maxNodes != 0U && config.maxNodes < 15000U) return false;
    if (!duck_chess_rules_internal::IsValidDuck(root, duck)) return false;
    uint8_t attackerKing, rook, loneKing;
    if (!IsCleanRookEnding(root, attackerKing, rook, loneKing)) return false;
    const uint8_t rootRank = RookWinRank(attackerKing, rook, loneKing);
    if (rootRank == 0U) return false;

    rootFrame.Begin(root, duck, 1U, -INFINITY_SCORE, INFINITY_SCORE);
    bool complete = true, have = false;
    uint8_t bestWorst = 255U;
    uint16_t bestSum = 0xFFFFU;
    int32_t bestRaw = -INFINITY_SCORE;
    int32_t bestAdjusted = -INFINITY_SCORE;
    CompoundMove bestMove;
    while (rootFrame.Next()) {
        config.progressObserver.Publish(stats.nodesVisited);
        if (cancel != nullptr && cancel(cancelContext)) { stats.canceled = true; return false; }
        if (config.maxNodes != 0U && stats.nodesVisited >= config.maxNodes) { complete = false; break; }
        ++stats.nodesVisited;
        ++stats.candidateTurns;
        const CompoundMove candidate = rootFrame.candidate;
        if (candidate.capturedKing) { // InspectRoot already prioritizes these.
            continue;
        }
        uint8_t nextAttackerKing = attackerKing, nextRook = rook;
        if (candidate.from == attackerKing) nextAttackerKing = candidate.to;
        if (candidate.from == rook) nextRook = candidate.to;
        uint64_t replies = GenerateDestinations(rootFrame.afterChess, candidate.duck, loneKing);
        if (replies == 0ULL) continue; // Fowling awards the defender the win.
        uint8_t worst = 0U;
        uint16_t sum = 0U;
        bool valid = true;
        while (replies != 0ULL) {
            config.progressObserver.Publish(stats.nodesVisited);
            if (cancel != nullptr && cancel(cancelContext)) { stats.canceled = true; return false; }
            if (config.maxNodes != 0U && stats.nodesVisited >= config.maxNodes) { complete = false; break; }
            ++stats.nodesVisited;
            const uint8_t to = static_cast<uint8_t>(__builtin_ctzll(replies));
            replies &= replies - 1ULL;
            if (to == nextAttackerKing) { valid = false; break; }
            uint8_t rank = 0U;
            if (to == nextRook) {
                rank = Distance(nextAttackerKing, nextRook) == 1 ? 1U : 0U;
            } else {
                rank = RookWinRank(nextAttackerKing, nextRook, to);
            }
            if (rank == 0U) { valid = false; break; }
            worst = std::max(worst, rank);
            sum = static_cast<uint16_t>(sum + rank);
        }
        if (!complete) break;
        if (!valid || worst >= rootRank) continue;
        const Pieces leaf = PreparePieces(rootFrame.afterChess);
        const int32_t raw = -Evaluate(rootFrame.afterChess, candidate.duck, leaf);
        const bool repeatedMove = candidate.from == config.duckRepeatedFrom &&
            candidate.to == config.duckRepeatedTo && candidate.promotion == '\0';
        const int32_t adjusted = repeatedMove ? RepeatValue(raw) : raw;
        if (!have || worst < bestWorst || (worst == bestWorst && sum < bestSum) ||
            (worst == bestWorst && sum == bestSum && adjusted > bestAdjusted)) {
            have = true;
            bestWorst = worst;
            bestSum = sum;
            bestRaw = raw;
            bestAdjusted = adjusted;
            bestMove = candidate;
        }
    }
    if (!complete || !have) return false;
    if (!FormatTurn(bestMove, bestRaw, out)) return false;
    stats.completedDepth = 1U;
    stats.completed = true;
    Publish(config, bestMove, 1U, bestRaw, root.sideToMove, stats.nodesVisited);
    return true;
}
} // namespace

bool SearchState::Run(const DuckPosition& root, uint8_t duck,
                      const DuckChessSearchConfig& request, DuckChessTurn& outTurn,
                      DuckChessSearchStats& outStats, DuckChessSearchCancelCallback stop,
                      void* stopContext) {
    config = request;
    orderCache.fill(OrderEntry{});
    stats = &outStats;
    cancel = stop;
    cancelContext = stopContext;
    if (TryRookRankDescent(root, duck, config, outTurn, outStats, stop, stopContext, frames[0])) return true;
    if (outStats.canceled) return false;
    const uint8_t requestedDepth = config.maxDepth != 0U ? config.maxDepth :
        (config.continuousAnalysis ? FRAME_COUNT - 1U : (config.difficulty < 8U ? 1U : 2U));
    const uint8_t depthLimit = std::min<uint8_t>(requestedDepth, FRAME_COUNT - 1U);
    bool havePublished = false;
    CompoundMove previous{};
    Pieces leafPieces;
    bool repeatEnabled = false;
    if (config.duckRepeatedFrom < 64U && config.duckRepeatedTo < 64U) {
        const Pieces rootPieces = PreparePieces(root);
        const unsigned side = static_cast<unsigned>(root.sideToMove);
        repeatEnabled = rootPieces.loneSide == 1U - side &&
            (side == 0 ? rootPieces.whiteMaterial : -rootPieces.whiteMaterial) > 0;
    }
    const auto repeated = [&](const CompoundMove& move) {
        return repeatEnabled && move.from == config.duckRepeatedFrom && move.to == config.duckRepeatedTo &&
            move.from < 64U && LowerPiece(root.board[move.from]) != 'p' &&
            root.board[move.to] == '\0' && move.promotion == '\0' && !move.capturedKing;
    };
    for (uint8_t depth = 1U; depth <= depthLimit; ++depth) {
        uint8_t ply = 0U;
        int32_t rootRaw = -INFINITY_SCORE;
        BeginFrame(0U, root, duck, depth, -INFINITY_SCORE, INFINITY_SCORE, previous);
        while (true) {
            if (Stopped()) return havePublished;
            Frame& frame = frames[ply];
            if (frame.remaining != 0U && frame.Next()) {
                ++stats->nodesVisited;
                if (ply == 0U) ++stats->candidateTurns;
                if (frame.candidate.capturedKing) {
                    frame.Accept(WIN, TieKey(config.rngSeed, frame.candidate), ply == 0U && depth == 1U);
                    continue;
                }
                const int32_t upper = ply == 0U && repeated(frame.candidate)
                    ? RepeatRawUpper(frame.alpha) : frame.alpha;
                BeginFrame(ply + 1U, frame.afterChess, frame.candidate.duck,
                           frame.remaining - 1U, -frame.beta, -upper);
                ++ply;
                continue;
            }
            int32_t score = frame.haveMove ? frame.score : WIN;
            if (frame.remaining == 0U) {
                // A depth-one parent visits all placements of its current
                // chess move consecutively. LoadMove invalidates this group.
                Frame& parent = frames[ply - 1U];
                if (!parent.leafPiecesPrepared) {
                    leafPieces = PreparePieces(frame.position);
                    parent.leafPiecesPrepared = true;
                }
                score = Evaluate(frame.position, frame.duck, leafPieces);
            }
            if (frame.remaining != 0U && frame.haveBest) {
                orderCache[frame.orderKey & (orderCache.size() - 1U)] = {frame.orderKey, frame.best};
            }
            if (ply == 0U) break;
            Frame& parent = frames[--ply];
            // A fail-low bound is not an exact tie. Preserve the proven best;
            // seeded tie choice is sound only for fully evaluated depth1 leaves.
            const int32_t raw = -score;
            const int32_t value = ply == 0U && repeated(parent.candidate) ? RepeatValue(raw) : raw;
            const uint32_t tie = TieKey(config.rngSeed, parent.candidate);
            const bool rootReplace = ply == 0U && (!parent.haveBest || value > parent.score ||
                (depth == 1U && value == parent.score && tie < parent.bestTie));
            if (rootReplace) rootRaw = raw;
            parent.Accept(value, tie, ply == 0U && depth == 1U);
        }
        const Frame& complete = frames[0];
        if (!complete.haveBest) { stats->completed = true; return false; }
        if (!FormatTurn(complete.best, rootRaw, outTurn)) return havePublished;
        previous = complete.best;
        stats->completedDepth = depth;
        config.progressObserver.Publish(stats->nodesVisited);
        Publish(config, complete.best, depth, rootRaw, root.sideToMove, stats->nodesVisited);
        havePublished = true;
        if (complete.score == WIN || complete.score == -WIN) { stats->completed = true; return true; }
    }
    stats->depthLimitReached = requestedDepth >= FRAME_COUNT - 1U;
    stats->completed = true;
    return havePublished;
}

bool FindTurn(std::byte* storage, const char* fen, uint8_t duck,
              const DuckChessSearchConfig& config, DuckChessTurn& turn,
              DuckChessSearchStats& stats, DuckChessSearchCancelCallback cancel, void* context) {
    turn = DuckChessTurn{};
    stats = DuckChessSearchStats{};
    DuckPosition root;
    if (!duck_chess_rules_internal::ParseDuckPosition(fen, root) ||
        !duck_chess_rules_internal::IsValidDuck(root, duck)) return false;
    const auto status = InspectRoot(root, duck, config, turn, stats, cancel, context);
    if (status != RootStatus::Ready) return status == RootStatus::KingCapture;

    static_assert(std::is_trivially_destructible_v<SearchState>);
    auto* state = ::new (storage) SearchState{};
    stats.workspaceBytes = sizeof(SearchState);
    return state->Run(root, duck, config, turn, stats, cancel, context);
}

bool PlaceDuck(const DuckPosition& position, uint8_t duck,
               const DuckChessSearchConfig& config, uint8_t& destination,
               DuckChessSearchStats& stats, DuckChessSearchCancelCallback cancel,
               void* cancelContext) {
    int32_t best = -INFINITY_SCORE;
    uint32_t bestTie = std::numeric_limits<uint32_t>::max();
    const Pieces pieces = PreparePieces(position);
    for (uint8_t square = 0U; square < 64U; ++square) {
        config.progressObserver.Publish(stats.nodesVisited);
        if (cancel != nullptr && cancel(cancelContext)) stats.canceled = true;
        if (stats.canceled || (config.maxNodes != 0U && stats.nodesVisited >= config.maxNodes)) break;
        if (square == duck || position.board[square] != '\0') continue;
        ++stats.nodesVisited;
        ++stats.candidateTurns;
        const int32_t score = -Evaluate(position, square, pieces);
        const uint32_t tie = TieKey(config.rngSeed, CompoundMove{0U, 0U, '\0', square});
        if (destination == DUCK_CHESS_INVALID_SQUARE || score > best || (score == best && tie < bestTie)) {
            destination = square;
            best = score;
            bestTie = tie;
        }
    }
    stats.completed = !stats.canceled && (config.maxNodes == 0U || stats.nodesVisited < config.maxNodes);
    config.progressObserver.Publish(stats.nodesVisited);
    return destination < 64U;
}

} // namespace litch_max::duck_chess_search_internal

namespace litch_max {

bool FindImmediateDuckChessTurn(const char* fen, const uint8_t duck,
                                DuckChessTurn& outTurn) {
    using namespace duck_chess_search_internal;
    using namespace duck_chess_rules_internal;
    outTurn = DuckChessTurn{};
    DuckPosition root;
    if (!ParseDuckPosition(fen, root) || !IsValidDuck(root, duck)) return false;
    CompoundMove best;
    DuckPosition bestPosition;
    int32_t bestScore = -INFINITY_SCORE;
    bool found = false;
    for (uint8_t from = 0U; from < 64U; ++from) {
        uint64_t destinations = GenerateDestinations(root, duck, from);
        while (destinations != 0ULL) {
            const uint8_t to = static_cast<uint8_t>(__builtin_ctzll(destinations));
            destinations &= destinations - 1ULL;
            ParsedUciMove move;
            move.fromSquare = from;
            move.toSquare = to;
            move.hasPromotion = LowerPiece(root.board[from]) == 'p' && (to < 8U || to >= 56U);
            move.promotionSuffixLower = move.hasPromotion ? 'q' : '\0';
            DuckPosition after = root;
            MoveCapture capture;
            if (!ApplyMove(after, duck, move, capture)) continue;
            const bool kingCapture = LowerPiece(capture.piece) == 'k';
            const int32_t score = kingCapture ? WIN : -Evaluate(after, duck, PreparePieces(after));
            if (found && score <= bestScore) continue;
            found = true;
            bestScore = score;
            best = {from, to, move.promotionSuffixLower, DUCK_CHESS_INVALID_SQUARE, kingCapture};
            bestPosition = after;
            if (kingCapture) return FormatTurn(best, score, outTurn);
        }
    }
    if (!found) return false;
    DuckChessSearchConfig config;
    config.maxNodes = 0U;
    DuckChessSearchStats stats;
    if (!PlaceDuck(bestPosition, duck, config, best.duck, stats, nullptr, nullptr)) return false;
    return FormatTurn(best, -Evaluate(bestPosition, best.duck, PreparePieces(bestPosition)), outTurn);
}

} // namespace litch_max
