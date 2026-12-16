#include "litch_max/classic_chess_parallel.hpp"
#include "classic_chess_root_partition.hpp"
#include "classic_chess_rust_search.hpp"
#include <algorithm>
#include <atomic>
#include <new>
#include <type_traits>

namespace litch_max::classic_chess {
namespace {
constexpr unsigned DepthSlots = 32U;
static_assert(DepthSlots >= 2U, "parallel root slots include depth 1 through MAX_PLY - 1");
uint32_t Add(uint32_t a, uint32_t b) { return UINT32_MAX - a < b ? UINT32_MAX : a + b; }
bool Overlaps(const void* a, size_t an, const void* b, size_t bn) {
    const auto x = reinterpret_cast<uintptr_t>(a), y = reinterpret_cast<uintptr_t>(b);
    if (an > UINTPTR_MAX - x || bn > UINTPTR_MAX - y)
        return true;
    return x < y + bn && y < x + an;
}
uint16_t Pack(mcumax_position_move m) {
    return ((m.from >> 4U) * 8U + (m.from & 7U)) | (((m.to >> 4U) * 8U + (m.to & 7U)) << 6U) |
           (uint16_t(m.promotion) << 12U);
}
void Select(SearchResult& result, const ThinkCandidate& candidate) {
    result.move = {uint8_t((candidate.fromSquare / 8U) * 16U + candidate.fromSquare % 8U),
                   uint8_t((candidate.toSquare / 8U) * 16U + candidate.toSquare % 8U),
                   uint8_t(candidate.promotion == 'q'   ? MCUMAX_QUEEN
                           : candidate.promotion == 'r' ? MCUMAX_ROOK
                           : candidate.promotion == 'b' ? MCUMAX_BISHOP
                           : candidate.promotion == 'n' ? MCUMAX_KNIGHT
                                                        : 0U)};
    result.available = true;
    result.score = static_cast<int16_t>(candidate.score);
    result.completedDepth = candidate.completedDepth;
    result.preliminaryOnly = candidate.rootKind == ThinkRootKind::ClassicPreliminary;
}
} // namespace

SearchResult SearchWorkspace::RunPartitioned(const mcumax_position& position,
                                             const SearchConfig& config,
                                             const detail::RootPartition* partition) {
    // Opt-in glue only. The ordinary Run retains its original call path and
    // stack frame; the static preliminary still searches the complete root.
    SearchResult preliminary{};
    if ((config.preliminaryRoot || config.firstRootNodeReserve != 0U) &&
        config.minimumDepth <= 1U && config.maxDepth != 0U) {
        auto request = config;
        request.staticLeafOnly = true;
        preliminary = Run(position, request);
        if (preliminary.terminal || preliminary.interrupted)
            return preliminary;
    }
    return rust_port::Run(m_storage, position, config, preliminary, partition);
}

struct ParallelSearchWorkspace::Invocation {
    struct Lane {
        Invocation* owner = nullptr;
        unsigned index = 0U;
        SearchConfig config{};
        detail::RootPartition partition{};
        SearchResult result{};
        ThinkCandidate roots[DepthSlots - 1U]{};
        std::atomic<unsigned> depth{0U};
        std::atomic<uint32_t> nodes{0U};
    } lane[2];
    SearchWorkspace* primary = nullptr;
    void* secondary = nullptr;
    mcumax_position root{};
    SearchConfig request{};
    uint16_t moves[256]{};
    uint16_t count = 0U;
    ThinkCandidate preliminary{};
    std::atomic<bool> cancelled{false}, contractViolation{false};
    std::atomic<unsigned> entered{0U};
    unsigned publishedDepth = 0U;

    uint32_t Nodes() const {
        return Add(lane[0].nodes.load(std::memory_order_acquire),
                   lane[1].nodes.load(std::memory_order_acquire));
    }
    // Only lane0 calls this while entries run. Caller makes one final call
    // after runPair has joined, so public callbacks never run concurrently.
    void Flush() {
        const unsigned depth = std::min(lane[0].depth.load(std::memory_order_acquire),
                                        lane[1].depth.load(std::memory_order_acquire));
        while (publishedDepth < depth) {
            const unsigned d = ++publishedDepth;
            const auto& a = lane[0].roots[d - 1U];
            const auto& b = lane[1].roots[d - 1U];
            auto candidate = b.score > a.score ? b : a;
            candidate.completedNodes = Add(a.completedNodes, b.completedNodes);
            request.candidateObserver.RootCompleted(candidate);
            if (d >= request.minimumDepth)
                request.candidateObserver.Publish(candidate);
        }
    }
    static bool Stop(void* context) {
        auto& self = *static_cast<Lane*>(context)->owner;
        if (self.cancelled.load(std::memory_order_acquire))
            return true;
        if (self.request.shouldStop && self.request.shouldStop(self.request.stopContext)) {
            self.cancelled.store(true, std::memory_order_release);
            return true;
        }
        return false;
    }
    static void Cooperate(void* context, uint32_t nodes) {
        auto& lane = *static_cast<Lane*>(context);
        const auto& original = lane.owner->request;
        if (original.cooperate)
            original.cooperate(original.cooperateContext, nodes);
    }
    static void Progress(void* context, uint32_t nodes) {
        auto& lane = *static_cast<Lane*>(context);
        lane.nodes.store(nodes, std::memory_order_release);
        if (lane.index == 0U) {
            lane.owner->Flush();
            lane.owner->request.progressObserver.Publish(lane.owner->Nodes());
        }
    }
    static void Completed(void* context, const ThinkCandidate& candidate) {
        auto& lane = *static_cast<Lane*>(context);
        auto& self = *lane.owner;
        if (candidate.rootKind == ThinkRootKind::ClassicPreliminary && lane.index == 0U) {
            self.preliminary = candidate;
            self.request.candidateObserver.RootCompleted(candidate);
            self.request.candidateObserver.Publish(candidate);
        } else if (candidate.rootKind == ThinkRootKind::ClassicFull &&
                   candidate.completedDepth != 0U && candidate.completedDepth < DepthSlots) {
            lane.roots[candidate.completedDepth - 1U] = candidate;
            lane.depth.store(candidate.completedDepth, std::memory_order_release);
            if (lane.index == 0U)
                self.Flush();
        }
    }
};

void ParallelSearchWorkspace::Enter(void* context, unsigned index) {
    auto& self = *static_cast<Invocation*>(context);
    if (index > 1U ||
        (self.entered.fetch_or(1U << index, std::memory_order_acq_rel) & (1U << index))) {
        self.contractViolation.store(true, std::memory_order_release);
        return;
    }
    auto& lane = self.lane[index];
    lane.result = index == 0U
                      ? self.primary->RunPartitioned(self.root, lane.config, &lane.partition)
                      : rust_port::Run(self.secondary, self.root, lane.config, {}, &lane.partition);
    lane.nodes.store(lane.result.nodes, std::memory_order_release);
}

size_t ParallelSearchWorkspace::RequiredBytes() { return sizeof(ParallelSearchWorkspace); }

SearchResult ParallelSearchWorkspace::Run(SearchWorkspace& primary, const mcumax_position& position,
                                          const SearchConfig& config,
                                          const ParallelSearchOptions& options,
                                          ParallelSearchReceipt* receipt) {
    static_assert(sizeof(Invocation) <= sizeof(m_storage));
    static_assert(alignof(Invocation) <= alignof(ParallelSearchWorkspace));
    static_assert(std::is_trivially_destructible_v<Invocation>);
    static_assert(std::is_aggregate_v<SearchConfig>, "preserve public aggregate initialization");
    ParallelSearchReceipt local{};
    auto& report = receipt ? *receipt : local;
    report = {};
    auto fallback = [&](ParallelFallback reason) {
        report.fallback = reason;
        auto result = primary.Run(position, config);
        report.lane[0] = result;
        report.laneNodeLimits[0] = config.maxNodes;
        return result;
    };
    if (config.algorithm != SearchAlgorithm::Esp32RustChess || config.staticLeafOnly ||
        config.maxDepth == 0U)
        return fallback(ParallelFallback::UnsupportedPolicy);
    if (!options.runPair)
        return fallback(ParallelFallback::MissingExecutor);
    if (!options.secondaryStorage ||
        options.secondaryBytes < SearchWorkspace::RustSearchRequiredBytes() ||
        (reinterpret_cast<uintptr_t>(options.secondaryStorage) & 15U))
        return fallback(ParallelFallback::InvalidStorage);
    if (Overlaps(options.secondaryStorage, options.secondaryBytes, &primary, sizeof(primary)) ||
        Overlaps(options.secondaryStorage, options.secondaryBytes, this, sizeof(*this)) ||
        Overlaps(&primary, sizeof(primary), this, sizeof(*this)) ||
        Overlaps(options.secondaryStorage, options.secondaryBytes, &position, sizeof(position)) ||
        Overlaps(options.secondaryStorage, options.secondaryBytes, &config, sizeof(config)) ||
        Overlaps(options.secondaryStorage, options.secondaryBytes, &options, sizeof(options)) ||
        (receipt &&
         Overlaps(options.secondaryStorage, options.secondaryBytes, receipt, sizeof(*receipt))))
        return fallback(ParallelFallback::Overlap);
    uint32_t caps[2]{};
    if (options.laneNodeLimits[0] || options.laneNodeLimits[1]) {
        if (!options.laneNodeLimits[0] || !options.laneNodeLimits[1] ||
            (config.maxNodes &&
             uint64_t(options.laneNodeLimits[0]) + options.laneNodeLimits[1] > config.maxNodes))
            return fallback(ParallelFallback::InsufficientBudget);
        caps[0] = options.laneNodeLimits[0];
        caps[1] = options.laneNodeLimits[1];
    } else if (config.maxNodes) {
        if (config.maxNodes < 2U)
            return fallback(ParallelFallback::InsufficientBudget);
        caps[0] = config.maxNodes / 2U + config.maxNodes % 2U;
        caps[1] = config.maxNodes / 2U;
    }
    auto& invocation = *::new (m_storage) Invocation{};
    invocation.root = position;
    invocation.request = config;
    invocation.primary = &primary;
    invocation.secondary = options.secondaryStorage;
    mcumax_position_iterator iterator;
    mcumax_position_iterator_init(&iterator);
    mcumax_position_move move;
    while (mcumax_position_iterator_next_legal(&invocation.root, &iterator, &move)) {
        if (invocation.count == 256U)
            return fallback(ParallelFallback::UnsupportedPolicy);
        invocation.moves[invocation.count++] = Pack(move);
    }
    report.legalRoots = invocation.count;
    if (invocation.count < 2U)
        return fallback(ParallelFallback::ZeroOrOneRoot);
    std::sort(invocation.moves, invocation.moves + invocation.count);
    for (unsigned i = 0U; i != 2U; ++i) {
        auto& lane = invocation.lane[i];
        lane.owner = &invocation;
        lane.index = i;
        lane.partition = {invocation.moves, invocation.count, static_cast<uint8_t>(i)};
        lane.config = config;
        lane.config.maxNodes = caps[i];
        if (i == 1U) {
            lane.config.preliminaryRoot = false;
            lane.config.firstRootNodeReserve = 0U;
        }
        lane.config.shouldStop = Invocation::Stop;
        lane.config.stopContext = &lane;
        lane.config.cooperate = Invocation::Cooperate;
        lane.config.cooperateContext = &lane;
        lane.config.progressObserver = {Invocation::Progress, &lane};
        lane.config.candidateObserver = {nullptr, &lane, Invocation::Completed, nullptr};
        report.laneRoots[i] = (invocation.count + 1U - i) / 2U;
        report.laneNodeLimits[i] = caps[i];
    }
    const bool accepted = options.runPair(options.executor, Enter, &invocation);
    if (!accepted && invocation.entered.load(std::memory_order_acquire) == 0U)
        return fallback(ParallelFallback::ExecutorRefused);
    if (!accepted || invocation.entered.load(std::memory_order_acquire) != 3U ||
        invocation.contractViolation.load(std::memory_order_acquire)) {
        report.fallback = ParallelFallback::ExecutorContractViolation;
        return {}; // Never reuse a primary after a contract-violating partial dispatch.
    }
    report.usedParallel = true;
    invocation.Flush();
    report.lane[0] = invocation.lane[0].result;
    report.lane[1] = invocation.lane[1].result;
    const auto& a = report.lane[0];
    const auto& b = report.lane[1];
    SearchResult result{};
#define SUM(field) result.field = Add(a.field, b.field)
    SUM(nodes);
    SUM(horizonNodes);
    SUM(cacheOrderHits);
    SUM(cacheCutoffs);
    SUM(reversibleBoundRefusals);
    SUM(scoutSearches);
    SUM(pvResearches);
    SUM(scoutInterruptions);
    SUM(pvResearchInterruptions);
    SUM(stackLimitedNodes);
#undef SUM
    result.interrupted =
        a.interrupted || b.interrupted || invocation.cancelled.load(std::memory_order_acquire);
    result.terminal = a.terminal && b.terminal;
    if (result.terminal)
        result.score = a.score;
    const unsigned depth =
        std::min(invocation.lane[0].depth.load(), invocation.lane[1].depth.load());
    report.commonDepth = static_cast<uint8_t>(depth);
    if (depth) {
        const auto& ar = invocation.lane[0].roots[depth - 1U];
        const auto& br = invocation.lane[1].roots[depth - 1U];
        report.selectedLane = br.score > ar.score ? 1U : 0U;
        const auto& selected = report.selectedLane ? br : ar;
        result.completedDepth = static_cast<uint8_t>(depth);
        result.score = static_cast<int16_t>(selected.score);
        if (depth >= config.minimumDepth)
            Select(result, selected);
    } else if (invocation.preliminary.IsAvailable() && !result.terminal) {
        Select(result, invocation.preliminary);
    }
    config.progressObserver.Publish(result.nodes);
    return result;
}
} // namespace litch_max::classic_chess
