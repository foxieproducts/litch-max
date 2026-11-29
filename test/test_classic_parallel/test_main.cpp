#include "litch_max/classic_chess_parallel.hpp"
#include "../../src/classic_chess_fen.hpp"
#include "../../src/classic_chess_root_partition.hpp"
#include "../support/allocation_probe.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <type_traits>
using namespace litch_max;
using namespace litch_max::classic_chess;
namespace {
void Check(bool value, const char* message) {
    if (!value) {
        std::fprintf(stderr, "parallel: %s\n", message);
        std::exit(1);
    }
}
mcumax_position Position(const char* fen) {
    mcumax_struct game{};
    mcumax_position p{};
    Check(internal::TryParseFen(fen, game) && mcumax_position_import(&p, &game), "parse");
    return p;
}
bool Same(const SearchResult& a, const SearchResult& b) {
    return a.move.from == b.move.from && a.move.to == b.move.to &&
           a.move.promotion == b.move.promotion && a.score == b.score &&
           a.completedDepth == b.completedDepth && a.nodes == b.nodes &&
           a.horizonNodes == b.horizonNodes && a.cacheOrderHits == b.cacheOrderHits &&
           a.cacheCutoffs == b.cacheCutoffs &&
           a.reversibleBoundRefusals == b.reversibleBoundRefusals &&
           a.scoutSearches == b.scoutSearches && a.pvResearches == b.pvResearches &&
           a.scoutInterruptions == b.scoutInterruptions &&
           a.pvResearchInterruptions == b.pvResearchInterruptions && a.available == b.available &&
           a.interrupted == b.interrupted && a.terminal == b.terminal &&
           a.preliminaryOnly == b.preliminaryOnly && a.stackLimitedNodes == b.stackLimitedNodes;
}
bool Concurrent(void*, ParallelEntry entry, void* p) {
    std::thread other([=] { entry(p, 1); });
    entry(p, 0);
    other.join();
    return true;
}
bool Reverse(void*, ParallelEntry entry, void* p) {
    entry(p, 1);
    entry(p, 0);
    return true;
}
bool Refuse(void*, ParallelEntry, void*) { return false; }
bool Broken(void*, ParallelEntry entry, void* p) {
    entry(p, 0);
    return true;
}
struct Fixture {
    SearchWorkspace primary;
    ParallelSearchWorkspace coordination;
    alignas(16) std::array<std::byte, sizeof(SearchWorkspace)> secondary{};
    ParallelSearchOptions Options() {
        return {secondary.data(),
                SearchWorkspace::RustSearchRequiredBytes(),
                Concurrent,
                nullptr,
                {4096, 4096}};
    }
};
struct Observer {
    std::atomic<bool> cancel{false};
    std::atomic<unsigned> calls{0};
    unsigned roots = 0, published = 0, full = 0, lastDepth = 0, minimum = 1;
    uint32_t progress = 0;
    bool cancelOnFull = false;
    static bool Stop(void* p) { return static_cast<Observer*>(p)->cancel.load(); }
    static void Work(void* p, uint32_t) { ++static_cast<Observer*>(p)->calls; }
    static void Root(void* p, const ThinkCandidate& c) {
        auto& s = *static_cast<Observer*>(p);
        ++s.roots;
        Check(c.IsAvailable(), "whole candidate available");
        if (c.rootKind == ThinkRootKind::ClassicFull) {
            Check(c.completedDepth > s.lastDepth, "strict full depth order");
            s.lastDepth = c.completedDepth;
            ++s.full;
            if (s.cancelOnFull)
                s.cancel.store(true);
        }
    }
    static void Publish(void* p, const ThinkCandidate& c) {
        auto& s = *static_cast<Observer*>(p);
        ++s.published;
        Check(c.completedDepth >= s.minimum, "minimum depth publication");
    }
    static void Progress(void* p, uint32_t n) {
        auto& s = *static_cast<Observer*>(p);
        Check(n >= s.progress, "monotonic total progress");
        s.progress = n;
    }
    void Attach(SearchConfig& c) {
        c.shouldStop = Stop;
        c.stopContext = this;
        c.cooperate = Work;
        c.cooperateContext = this;
        c.candidateObserver = {Publish, this, Root, nullptr};
        c.progressObserver = {Progress, this};
        minimum = c.minimumDepth;
    }
};
SearchConfig Config() {
    SearchConfig c;
    c.algorithm = SearchAlgorithm::Esp32RustChess;
    c.evaluationBackend = EvaluationBackend::Nnue;
    c.maxDepth = 5;
    c.maxNodes = 8192;
    c.reversibleHalfmoves = 0;
    return c;
}
void FallBacks(const mcumax_position& p) {
    Fixture f;
    auto c = Config();
    SearchWorkspace baseline;
    const auto expected = baseline.Run(p, c);
    auto o = f.Options();
    ParallelSearchReceipt r;
    auto check = [&](ParallelFallback why) {
        auto got = f.coordination.Run(f.primary, p, c, o, &r);
        Check(!r.usedParallel && r.fallback == why && Same(got, baseline.Run(p, c)),
              "exact ordinary fallback");
    };
    o.runPair = nullptr;
    check(ParallelFallback::MissingExecutor);
    o = f.Options();
    o.secondaryBytes = SearchWorkspace::RustSearchRequiredBytes() - 1;
    check(ParallelFallback::InvalidStorage);
    o = f.Options();
    o.secondaryStorage = f.secondary.data() + 1;
    check(ParallelFallback::InvalidStorage);
    o = f.Options();
    o.secondaryStorage = &f.primary;
    check(ParallelFallback::Overlap);
    o = f.Options();
    o.secondaryStorage = reinterpret_cast<std::byte*>(&f.primary) + 16;
    check(ParallelFallback::Overlap);
    o = f.Options();
    o.secondaryStorage = &f.coordination;
    check(ParallelFallback::Overlap);
    o = f.Options();
    o.runPair = Refuse;
    check(ParallelFallback::ExecutorRefused);
    o = f.Options();
    o.laneNodeLimits[1] = 0;
    check(ParallelFallback::InsufficientBudget);
    o = f.Options();
    c.maxNodes = 1;
    o.laneNodeLimits[0] = o.laneNodeLimits[1] = 0;
    check(ParallelFallback::InsufficientBudget);
    c = Config();
    o = f.Options();
    c.algorithm = SearchAlgorithm::LitchMax;
    check(ParallelFallback::UnsupportedPolicy);
    c = Config();
    c.staticLeafOnly = true;
    check(ParallelFallback::UnsupportedPolicy);
    c = Config();
    o = f.Options();
    o.runPair = Broken;
    auto broken = f.coordination.Run(f.primary, p, c, o, &r);
    Check(!broken.available && r.fallback == ParallelFallback::ExecutorContractViolation,
          "partial executor never ordinary fallback");
    (void)expected;
}
void Parallel(const mcumax_position& p) {
    Fixture f;
    auto c = Config();
    auto o = f.Options();
    ParallelSearchReceipt threaded, serial;
    Observer observer;
    observer.Attach(c);
    auto original = p;
    auto a = f.coordination.Run(f.primary, p, c, o, &threaded);
    Check(threaded.usedParallel && threaded.commonDepth && a.available, "parallel full root");
    Check(a.nodes == threaded.lane[0].nodes + threaded.lane[1].nodes && observer.calls == a.nodes &&
              observer.progress == a.nodes,
          "all executed work counted");
    Check(observer.full == threaded.commonDepth, "only common full roots delivered");
    Check(std::memcmp(&p, &original, sizeof(p)) == 0, "root immutable");
    c = Config();
    o.runPair = Reverse;
    const auto before = search_allocation_probe::calls;
    auto b = f.coordination.Run(f.primary, p, c, o, &serial);
    Check(before == search_allocation_probe::calls,
          "engine/executor sequential path allocates nothing");
    Check(Same(a, b) && Same(threaded.lane[0], serial.lane[0]) &&
              Same(threaded.lane[1], serial.lane[1]),
          "schedule independent exact work");
    c = Config();
    c.minimumDepth = 10;
    Observer floor;
    floor.Attach(c);
    auto hidden = f.coordination.Run(f.primary, p, c, o, &serial);
    Check(!hidden.available && floor.published == 0 && floor.full == serial.commonDepth,
          "minimum depth availability");
    c = Config();
    Observer cancelled;
    cancelled.cancel = true;
    cancelled.Attach(c);
    auto empty = f.coordination.Run(f.primary, p, c, o, &serial);
    Check(!empty.available && empty.interrupted && cancelled.full == 0,
          "pre-start cancellation has no partition result");
    c = Config();
    c.maxNodes = 0;
    o.laneNodeLimits[0] = o.laneNodeLimits[1] = 0;
    o.runPair = Concurrent;
    Observer during;
    during.cancelOnFull = true;
    during.Attach(c);
    auto stopped = f.coordination.Run(f.primary, p, c, o, &serial);
    Check(stopped.available && stopped.interrupted && serial.commonDepth >= 1,
          "cancel retains joined common root");
}
} // namespace
int main() {
    static_assert(std::is_aggregate_v<SearchConfig>);
    Check(SearchWorkspace::RustSearchRequiredBytes() == (sizeof(void*) == 4 ? 10304 : 10336),
          "compact secondary size unchanged");
    Check(ParallelSearchWorkspace::RequiredBytes() == sizeof(ParallelSearchWorkspace),
          "aligned coordination reservation");
    Check(sizeof(SearchWorkspace) == (sizeof(void*) == 4 ? 11600 : 11648),
          "default workspace unchanged");
    const auto start = Position("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1");
    FallBacks(start);
    Parallel(start);
    Parallel(Position("8/k1P5/2K5/8/8/8/8/8 w - - 0 1"));
    // Promotion identity remains part of partition membership, including all underpromotions.
    uint16_t promotions[] = {uint16_t(MCUMAX_QUEEN << 12), uint16_t(MCUMAX_ROOK << 12),
                             uint16_t(MCUMAX_BISHOP << 12), uint16_t(MCUMAX_KNIGHT << 12)};
    std::sort(std::begin(promotions), std::end(promotions));
    detail::RootPartition even{promotions, 4, 0}, odd{promotions, 4, 1};
    for (unsigned i = 0; i < 4; ++i)
        Check(even.Allows(promotions[i]) == (i % 2 == 0) &&
                  odd.Allows(promotions[i]) == (i % 2 == 1),
              "exact underpromotion membership");
    Fixture f;
    auto c = Config();
    auto o = f.Options();
    ParallelSearchReceipt r;
    const auto promotionRoot = Position("8/k1P5/2K5/8/8/8/8/8 w - - 0 1");
    auto promoted = f.coordination.Run(f.primary, promotionRoot, c, o, &r);
    Check(promoted.available && promoted.move.from == 18 && promoted.move.to == 2 &&
              promoted.move.promotion == MCUMAX_ROOK && r.commonDepth == 3,
          "common full root selects mating rook underpromotion over queen stalemate");
    const auto mate = Position("7k/6Q1/6K1/8/8/8/8/8 b - - 0 1");
    auto terminal = f.coordination.Run(f.primary, mate, c, o, &r);
    Check(terminal.terminal && !terminal.available && !r.usedParallel &&
              r.fallback == ParallelFallback::ZeroOrOneRoot,
          "terminal ordinary fallback");
    auto isolated = [&] {
        Fixture own;
        auto cfg = Config();
        auto opt = own.Options();
        opt.runPair = Reverse;
        ParallelSearchReceipt receipt;
        auto result = own.coordination.Run(own.primary, start, cfg, opt, &receipt);
        Check(result.available && receipt.usedParallel, "independent concurrent owners");
    };
    std::thread independent(isolated);
    isolated();
    independent.join();
    const auto forced = Position("k7/8/2K5/8/8/8/8/R7 b - - 0 1");
    auto only = f.coordination.Run(f.primary, forced, c, o, &r);
    Check(only.available && !r.usedParallel && r.legalRoots == 1 && only.move.from == 0 &&
              only.move.to == 1,
          "forced a8b8 ordinary fallback");
    c = Config();
    c.preliminaryRoot = true;
    c.firstRootNodeReserve = 16384;
    c.maxNodes = 33;
    o.laneNodeLimits[0] = 32;
    o.laneNodeLimits[1] = 1;
    Observer pre;
    pre.Attach(c);
    auto fallback = f.coordination.Run(f.primary, start, c, o, &r);
    Check(fallback.available && fallback.preliminaryOnly && r.commonDepth == 0 && pre.full == 0 &&
              pre.published == 1,
          "whole preliminary retained without a common full root");
    std::printf("parallel tests passed; primary=%zu secondary=%zu coordination=%zu\n",
                sizeof(SearchWorkspace), SearchWorkspace::RustSearchRequiredBytes(),
                sizeof(ParallelSearchWorkspace));
}
