#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#if defined(DUCK_ROOK_VERIFY_PRODUCTION_HEADER)
#include "../../src/duck_rook_rank.hpp"
#endif

using Bitboard = std::uint64_t;
static std::uint8_t winningRanks[64 * 64 * 64];
static uint32_t stateIndex(int a, int r, int l) {
    return (a * 64 + r) * 64 + l;
}
static int squareFromCoordinates(int r, int f) {
    return r * 8 + f;
}
static int transformSquare(int s, int t) {
    int r = s / 8, f = s % 8;
    switch (t) {
        case 0:
            return squareFromCoordinates(r, f);
        case 1:
            return squareFromCoordinates(f, 7 - r);
        case 2:
            return squareFromCoordinates(7 - r, 7 - f);
        case 3:
            return squareFromCoordinates(7 - f, r);
        case 4:
            return squareFromCoordinates(r, 7 - f);
        case 5:
            return squareFromCoordinates(7 - r, f);
        case 6:
            return squareFromCoordinates(f, r);
        default:
            return squareFromCoordinates(7 - f, 7 - r);
    }
}
static std::array<int, 3> canonicalLayout(int a, int r, int l) {
    std::array<int, 3> best{99, 99, 99};
    for (int t = 0; t < 8; t++) {
        std::array<int, 3> x{transformSquare(a, t), transformSquare(r, t), transformSquare(l, t)};
        if (x < best)
            best = x;
    }
    return best;
}
static uint32_t canonicalStateIndex(int a, int r, int l) {
    auto c = canonicalLayout(a, r, l);
    return stateIndex(c[0], c[1], c[2]);
}
static int canonicalLoneKingSquare(int square) {
    int best = 64;
    for (int t = 0; t < 8; t++)
        best = std::min(best, transformSquare(square, t));
    return best;
}
static int representativeIndex(int square) {
    int i = 0;
    for (int s = 0; s < 64; s++)
        if (canonicalLoneKingSquare(s) == s) {
            if (s == square)
                return i;
            ++i;
        }
    return -1;
}
static int bitCount(Bitboard x) {
    int count = 0;
    while (x) {
        x &= x - 1;
        ++count;
    }
    return count;
}
static int firstSetSquare(Bitboard x) {
    int square = 0;
    while ((x & Bitboard{1}) == 0) {
        x >>= 1;
        ++square;
    }
    return square;
}
static Bitboard squareBit(int x) {
    return Bitboard(1) << x;
}
struct ChessMove {
    int destination;
    Bitboard blockerPath;
    bool capturesLoneKing;
    bool isKingMove;
};
static int generateAttackingKingMoves(int from, int ownOther, int enemyKing, ChessMove* out) {
    int n = 0, rr = from / 8, ff = from % 8;
    for (int dr = -1; dr <= 1; dr++)
        for (int df = -1; df <= 1; df++) {
            if (!dr && !df)
                continue;
            int y = rr + dr, x = ff + df;
            if (y < 0 || y > 7 || x < 0 || x > 7)
                continue;
            int to = squareFromCoordinates(y, x);
            if (to == ownOther)
                continue;
            out[n++] = {to, squareBit(to), to == enemyKing, true};
        }
    return n;
}
static int generateDefenderKingMoves(int from, ChessMove* out) {
    int n = 0, rr = from / 8, ff = from % 8;
    for (int dr = -1; dr <= 1; dr++)
        for (int df = -1; df <= 1; df++) {
            if (!dr && !df)
                continue;
            int y = rr + dr, x = ff + df;
            if (y < 0 || y > 7 || x < 0 || x > 7)
                continue;
            int to = squareFromCoordinates(y, x);
            out[n++] = {to, squareBit(to), false, true};
        }
    return n;
}
static int generateRookMoves(int from, int a, int r, int l, ChessMove* out) {
    int n = 0;
    const int ds[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    for (auto& d : ds) {
        int y = from / 8 + d[0], x = from % 8 + d[1];
        Bitboard path = 0;
        while (y >= 0 && y < 8 && x >= 0 && x < 8) {
            int to = squareFromCoordinates(y, x);
            path |= squareBit(to);
            if (to == a || to == r)
                break;
            if (to == l) {
                out[n++] = {to, path, true, false};
                break;
            }
            out[n++] = {to, path, false, false};
            y += d[0];
            x += d[1];
        }
    }
    return n;
}
struct AttackerMoveList {
    ChessMove m[32];
    int n;
};
static Bitboard emptySquares(int a, int r, int l) {
    return ~(squareBit(a) | squareBit(r) | squareBit(l));
}
static AttackerMoveList generateAttackerMoves(int a, int r, int l) {
    AttackerMoveList z{};
    z.n = generateAttackingKingMoves(a, r, l, z.m);
    z.n += generateRookMoves(r, a, r, l, z.m + z.n);
    return z;
}
// Directly checks one rank certificate against every legal defender king reply
// for a fixed old-Duck square. This slower check is run on a deterministic sample.
static bool verifyOldDuckWitness(int a, int r, int l, std::uint8_t k, int oldDuck) {
    auto ms = generateAttackerMoves(a, r, l);
    for (int i = 0; i < ms.n; i++) {
        const ChessMove& m = ms.m[i];
        if (m.blockerPath & squareBit(oldDuck))
            continue;
        if (m.capturesLoneKing)
            return true;
        int a1 = m.isKingMove ? m.destination : a, r1 = m.isKingMove ? r : m.destination;
        Bitboard e = emptySquares(a1, r1, l);
        while (e) {
            int d = firstSetSquare(e);
            e &= e - 1;
            if (d == oldDuck)
                continue;
            ChessMove dm[8];
            int n = generateDefenderKingMoves(l, dm), legal = 0;
            bool safe = true;
            for (int j = 0; j < n; j++) {
                int to = dm[j].destination;
                if (to == d)
                    continue;
                ++legal;
                if (to == a1) {
                    safe = false;
                    break;
                }
                if (to == r1) {
                    if (k > 1 && std::max(abs(a1 / 8 - to / 8), abs(a1 % 8 - to % 8)) == 1)
                        continue;
                    safe = false;
                    break;
                }
                uint8_t cr = winningRanks[canonicalStateIndex(a1, r1, to)];
                if (cr == 0 || cr >= k) {
                    safe = false;
                    break;
                }
            }
            if (safe && legal)
                return true;
        }
    }
    return false;
}
// Adds the old-Duck squares for which this one attacker move has a valid
// replacement-Duck choice and every legal king reply is already certified at
// a lower rank. For a fixed move, one replacement Duck can suppress at most one
// otherwise-winning king reply, so the reply mask has at most one bad square.
static void addMoveCoverage(int a, int r, int l, const ChessMove& m, std::uint8_t bound, Bitboard oldDomain, Bitboard& covered) {
    int a1 = a, r1 = r, l1 = l;
    if (m.capturesLoneKing) {
        covered |= oldDomain & ~m.blockerPath;
        return;
    }
    if (m.isKingMove)
        a1 = m.destination;
    else
        r1 = m.destination;
    ChessMove dm[8];
    int nd = generateDefenderKingMoves(l1, dm);
    Bitboard legal = 0, bad = 0;
    for (int j = 0; j < nd; j++) {
        int to = dm[j].destination;
        legal |= squareBit(to);
        if (to == a1) {
            bad |= squareBit(to);
            continue;
        }
        if (to == r1) {
            if (bound >= 1 && std::max(abs(a1 / 8 - to / 8), abs(a1 % 8 - to % 8)) == 1)
                continue;
            bad |= squareBit(to);
            continue;
        }
        uint8_t cr = winningRanks[canonicalStateIndex(a1, r1, to)];
        if (cr == 0 || cr > bound)
            bad |= squareBit(to);
    }
    Bitboard afterEmpty = emptySquares(a1, r1, l1);
    Bitboard safe = 0;
    int nb = bitCount(bad), nl = bitCount(legal);
    if (nb == 0) {
        safe = afterEmpty;
        if (nl == 1)
            safe &= ~legal;
    } else if (nb == 1 && (legal & bad) && (nl > 1))
        safe = bad & afterEmpty;
    if (!safe)
        return;
    Bitboard validOld = 0;
    while (safe) {
        int d = firstSetSquare(safe);
        safe &= safe - 1;
        validOld |= oldDomain & ~m.blockerPath & ~squareBit(d);
    }
    covered |= validOld;
}
static std::vector<uint32_t> canonicalStates() {
    std::vector<uint32_t> v;
    for (int a = 0; a < 64; a++)
        for (int r = 0; r < 64; r++)
            for (int l = 0; l < 64; l++)
                if (a != r && a != l && r != l && canonicalStateIndex(a, r, l) == stateIndex(a, r, l))
                    v.push_back(stateIndex(a, r, l));
    return v;
}
static std::vector<uint8_t> packRankTable() {
    std::vector<uint8_t> values(10U * 64U * 64U, 0U);
    for (int l = 0; l < 64; l++)
        if (canonicalLoneKingSquare(l) == l) {
            int rep = representativeIndex(l);
            for (int a = 0; a < 64; a++)
                for (int r = 0; r < 64; r++)
                    if (a != r && a != l && r != l) {
                        uint32_t i = (uint32_t(rep) * 64U + a) * 64U + r;
                        values[i] = winningRanks[canonicalStateIndex(a, r, l)];
                    }
        }
    std::vector<uint8_t> bytes((values.size() * 5U + 7U) / 8U, 0U);
    for (uint32_t i = 0; i < values.size(); i++) {
        uint32_t off = i * 5U;
        unsigned sh = off % 8U;
        uint16_t v = uint16_t(values[i]) << sh;
        bytes[off / 8U] |= uint8_t(v);
        if (sh > 3U)
            bytes[off / 8U + 1U] |= uint8_t(v >> 8U);
    }
    return bytes;
}
static uint8_t lookupPackedRank(const std::vector<uint8_t>& bytes, int a, int r, int l) {
    if (a < 0 || a >= 64 || r < 0 || r >= 64 || l < 0 || l >= 64 || a == r || a == l || r == l)
        return 0;
    int best = 64, bt = 0;
    for (int t = 0; t < 8; t++) {
        int x = transformSquare(l, t);
        if (x < best) {
            best = x;
            bt = t;
        }
    }
    int rep = representativeIndex(best), aa = transformSquare(a, bt), rr = transformSquare(r, bt);
    uint32_t i = (uint32_t(rep) * 64U + aa) * 64U + rr, off = i * 5U;
    unsigned sh = off % 8U;
    uint16_t pair = bytes[off / 8U];
    if (off / 8U + 1U < bytes.size())
        pair |= uint16_t(bytes[off / 8U + 1U]) << 8U;
    return uint8_t((pair >> sh) & 31U);
}
static bool checkPackedLookup(const std::vector<uint8_t>& bytes) {
    uint64_t digest = 14695981039346656037ULL;
    uint32_t count = 0;
    for (int a = 0; a < 64; a++)
        for (int r = 0; r < 64; r++)
            for (int l = 0; l < 64; l++)
                if (a != r && a != l && r != l) {
                    uint8_t expected = winningRanks[canonicalStateIndex(a, r, l)], actual = lookupPackedRank(bytes, a, r, l);
                    if (actual != expected) {
                        std::fprintf(stderr, "lookupPackedRank mismatch a=%d r=%d l=%d expected=%u packed=%u\n", a, r, l, expected, actual);
                        return false;
                    }
#if defined(DUCK_ROOK_VERIFY_PRODUCTION_HEADER)
                    if (litch_max::duck_chess_search_internal::RookWinRank(uint8_t(a), uint8_t(r), uint8_t(l)) != expected) {
                        std::fprintf(stderr, "production API mismatch a=%d r=%d l=%d\n", a, r, l);
                        return false;
                    }
#endif
                    ++count;
                    digest = (digest ^ uint64_t(stateIndex(a, r, l) * 32U + actual)) * 1099511628211ULL;
                    for (int t = 0; t < 8; t++) {
                        int aa = transformSquare(a, t), rr = transformSquare(r, t), ll = transformSquare(l, t);
                        if (lookupPackedRank(bytes, aa, rr, ll) != expected) {
                            std::fprintf(stderr, "symmetry mismatch a=%d r=%d l=%d symmetry=%d\n", a, r, l, t);
                            return false;
                        }
#if defined(DUCK_ROOK_VERIFY_PRODUCTION_HEADER)
                        if (litch_max::duck_chess_search_internal::RookWinRank(uint8_t(aa), uint8_t(rr), uint8_t(ll)) != expected) {
                            std::fprintf(stderr, "production symmetry mismatch a=%d r=%d l=%d symmetry=%d\n", a, r, l, t);
                            return false;
                        }
#endif
                    }
                }
    for (auto x : std::array<std::array<int, 3>, 4>{{{{-1, 2, 3}}, {{64, 2, 3}}, {{2, 2, 3}}, {{2, 3, 3}}}})
        if (lookupPackedRank(bytes, x[0], x[1], x[2]) != 0)
            return false;
#if defined(DUCK_ROOK_VERIFY_PRODUCTION_HEADER)
    for (auto x : std::array<std::array<int, 3>, 4>{{{{-1, 2, 3}}, {{64, 2, 3}}, {{2, 2, 3}}, {{2, 3, 3}}}})
        if (litch_max::duck_chess_search_internal::RookWinRank(uint8_t(x[0]), uint8_t(x[1]), uint8_t(x[2])) != 0)
            return false;
#endif
    std::printf("lookup_layouts=%u all_symmetries=pass digest=%016llx table_bytes=%zu\n", count, (unsigned long long)digest, bytes.size());
    return count == 249984U;
}
static bool verifyAllLayoutCoverage(const std::vector<uint32_t>& ps) {
    // The compact recurrence proves forall(old Duck), exists(attacker move and
    // replacement Duck), forall(legal king replies). The mask begins with old
    // Duck squares where no attacker move is legal, then unions each move's
    // covered old-square set. Equality with the full empty-square domain is
    // therefore the required universal-old-Duck condition.
    uint32_t checked = 0;
    for (auto id : ps) {
        uint8_t k = winningRanks[id];
        if (!k)
            return false;
        int l = id % 64, t = id / 64, r = t % 64, a = t / 64;
        Bitboard domain = emptySquares(a, r, l), legal = 0, covered = 0;
        auto ms = generateAttackerMoves(a, r, l);
        for (int i = 0; i < ms.n; i++)
            legal |= domain & ~ms.m[i].blockerPath;
        covered = domain & ~legal;
        for (int i = 0; i < ms.n && covered != domain; i++) {
            if (ms.m[i].capturesLoneKing) {
                covered |= domain & ~ms.m[i].blockerPath;
                continue;
            }
            addMoveCoverage(a, r, l, ms.m[i], uint8_t(k - 1), domain, covered);
        }
        if (covered != domain) {
            std::fprintf(stderr, "old-duck coverage failure rank=%u a=%d r=%d l=%d\n", k, a, r, l);
            return false;
        }
        ++checked;
    }
    std::printf("all_layout_witness_masks=%u pass\n", checked);
    return checked == ps.size();
}
static bool verifySampledWitnesses(const std::vector<uint32_t>& ps) {
    unsigned cases = 0, picked[64] = {};
    uint64_t digest = 14695981039346656037ULL;
    for (auto id : ps) {
        uint8_t k = winningRanks[id];
        if (!k || picked[k] >= 16)
            continue;
        ++picked[k];
        int l = id % 64, t = id / 64, r = t % 64, a = t / 64;
        Bitboard old = emptySquares(a, r, l);
        while (old) {
            int d = firstSetSquare(old);
            old &= old - 1;
            if (!verifyOldDuckWitness(a, r, l, k, d)) {
                std::fprintf(stderr, "witness failure rank=%u a=%d r=%d l=%d duck=%d\n", k, a, r, l, d);
                return false;
            }
            ++cases;
            digest = (digest ^ uint64_t(id * 64 + d)) * 1099511628211ULL;
        }
    }
    std::printf("sampled_direct_witnesses=%u digest=%016llx\n", cases, (unsigned long long)digest);
    return true;
}
static std::string renderInclude(const std::vector<uint8_t>& bytes) {
    std::ostringstream out;
    out << "// Generated by tools/duck_rook/generate.cpp. Do not edit.\n";
    out << "inline constexpr std::uint8_t kDuckRookRankData[] = {\n";
    for (size_t i = 0; i < bytes.size(); i++) {
        if (i % 16 == 0)
            out << "    ";
        out << unsigned(bytes[i]);
        if (i + 1 < bytes.size())
            out << ',';
        if (i % 16 == 15 || i + 1 == bytes.size())
            out << '\n';
        else
            out << ' ';
    }
    out << "};\n";
    return out.str();
}
int main(int argc, char** argv) {
    bool check = false;
    std::string path = "src/duck_rook_rank_data.inc";
    if (argc > 1) {
        if (std::string(argv[1]) == "--check") {
            check = true;
            if (argc > 2)
                path = argv[2];
        } else if (std::string(argv[1]) == "--output") {
            if (argc != 3) {
                std::fprintf(stderr, "usage: generate [--check [path] | --output path]\n");
                return 2;
            }
            path = argv[2];
        } else {
            std::fprintf(stderr, "usage: generate [--check [path] | --output path]\n");
            return 2;
        }
    }
    auto ps = canonicalStates();
    if (ps.size() != 31332U) {
        std::fprintf(stderr, "canonical layout count mismatch: %zu\n", ps.size());
        return 1;
    }
    std::printf("canonical_layouts=%zu full_layouts=249984\n", ps.size());
    uint32_t total = 0;
    // This is a monotone least fixed point. At iteration k, replies are
    // accepted only when their child layout was assigned a rank <= k-1.
    // Updates are intentionally visible only to later layouts in this pass;
    // this can discover a certificate sooner but never admits a same-rank
    // cycle because the bound remains k-1.
    for (unsigned iter = 1; iter <= 63; iter++) {
        uint32_t changed = 0;
        for (auto id : ps) {
            if (winningRanks[id])
                continue;
            int l = id % 64, t = id / 64, r = t % 64, a = t / 64;
            Bitboard domain = emptySquares(a, r, l), legal = 0, covered = 0;
            auto ms = generateAttackerMoves(a, r, l);
            for (int i = 0; i < ms.n; i++)
                legal |= domain & ~ms.m[i].blockerPath;
            covered = domain & ~legal;
            for (int i = 0; i < ms.n && covered != domain; i++) {
                if (ms.m[i].capturesLoneKing) {
                    covered |= domain & ~ms.m[i].blockerPath;
                    continue;
                }
                addMoveCoverage(a, r, l, ms.m[i], uint8_t(iter - 1), domain, covered);
            }
            if (covered == domain) {
                winningRanks[id] = uint8_t(iter);
                ++changed;
            }
        }
        total += changed;
        std::printf("rank=%u added=%u total=%u\n", iter, changed, total);
        if (!changed)
            break;
    }
    uint32_t hist[64] = {};
    for (auto id : ps)
        hist[winningRanks[id]]++;
    for (int i = 1; i < 64; i++)
        if (hist[i])
            std::printf("rank_hist[%d]=%u\n", i, hist[i]);
    if (total != ps.size()) {
        std::fprintf(stderr, "rank saturation incomplete\n");
        return 1;
    }
    auto bytes = packRankTable();
    if (bytes.size() != 25600U || !checkPackedLookup(bytes) || !verifyAllLayoutCoverage(ps) || !verifySampledWitnesses(ps))
        return 1;
    const auto output = renderInclude(bytes);
    if (check) {
        std::ifstream in(path, std::ios::binary);
        std::ostringstream actual;
        actual << in.rdbuf();
        if (!in || actual.str() != output) {
            std::fprintf(stderr, "generated data differs from %s\n", path.c_str());
            return 1;
        }
        std::printf("--check passed for %s\n", path.c_str());
    } else {
        std::ofstream out(path, std::ios::binary);
        if (!out || !(out << output)) {
            std::fprintf(stderr, "cannot write %s\n", path.c_str());
            return 1;
        }
        std::printf("wrote %s bytes=%zu\n", path.c_str(), output.size());
    }
    return 0;
}
