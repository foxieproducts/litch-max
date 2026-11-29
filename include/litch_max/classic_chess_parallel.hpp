#pragma once
#include "litch_max/classic_chess_search.hpp"

namespace litch_max::classic_chess {
// Entries may run concurrently, in either order, but exactly once each. A true
// return joins BOTH entries (also on cancellation); false refuses before either
// starts. The library creates no threads/tasks and allocates no heap memory.
using ParallelEntry = void (*)(void* invocation, unsigned lane);
using RunSearchPair = bool (*)(void* executor, ParallelEntry entry, void* invocation);
struct ParallelSearchOptions {
    void* secondaryStorage = nullptr;
    size_t secondaryBytes = 0U;
    RunSearchPair runPair = nullptr;
    void* executor = nullptr;
    // Both zero: split config.maxNodes ceil/floor (zero means unbounded).
    // Both nonzero: exact per-lane caps, whose sum must fit config.maxNodes
    // when that total is nonzero. Primary preliminary reserve is additional.
    uint32_t laneNodeLimits[2]{};
};
enum class ParallelFallback : uint8_t {
    None,
    UnsupportedPolicy,
    MissingExecutor,
    InvalidStorage,
    Overlap,
    InsufficientBudget,
    ZeroOrOneRoot,
    ExecutorRefused,
    ExecutorContractViolation
};
struct ParallelSearchReceipt {
    bool usedParallel = false;
    ParallelFallback fallback = ParallelFallback::None;
    uint16_t legalRoots = 0U;
    uint16_t laneRoots[2]{};
    uint32_t laneNodeLimits[2]{};
    // Private partition results are diagnostics, never whole-root decisions.
    SearchResult lane[2]{};
    uint8_t commonDepth = 0U;
    uint8_t selectedLane = 0U;
};

// Opt-in caller-owned coordination, outside small task stacks. One owner per
// invocation. The primary retains its ordinary full-position preliminary pass;
// the secondary requires only RustSearchRequiredBytes(), aligned to 16 bytes.
// All arguments, receipt and callback state must remain alive until Run returns.
// Primary, coordination, input, options and receipt are distinct objects. Stop
// and cooperate callbacks may run concurrently; their contexts must be safe for
// both workers. Candidate/progress callbacks are serialized on lane0 or the
// calling thread after joining. See docs/parallel_classic_search.md.
class ParallelSearchWorkspace {
  public:
    ParallelSearchWorkspace() = default;
    ParallelSearchWorkspace(const ParallelSearchWorkspace&) = delete;
    ParallelSearchWorkspace& operator=(const ParallelSearchWorkspace&) = delete;
    SearchResult Run(SearchWorkspace& primary, const mcumax_position& position,
                     const SearchConfig& config, const ParallelSearchOptions& options,
                     ParallelSearchReceipt* receipt = nullptr);
    static size_t RequiredBytes();

  private:
    struct Invocation;
    static void Enter(void*, unsigned);
    alignas(16) std::byte m_storage[sizeof(void*) == 4 ? 2608U : 2768U];
};
} // namespace litch_max::classic_chess
