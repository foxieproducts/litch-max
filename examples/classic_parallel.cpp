#include "litch_max/classic_chess_parallel.hpp"
#include "litch_max/classic_game.hpp"
#include <array>
#include <iostream>
#include <thread>

// The platform owns scheduling and must join both entries before returning.
bool RunPair(void*, litch_max::classic_chess::ParallelEntry entry, void* invocation) {
    // If creating the second worker fails, refuse before either entry starts.
    std::thread second;
    try {
        second = std::thread([=] { entry(invocation, 1); });
    } catch (const std::system_error&) {
        return false;
    }
    entry(invocation, 0);
    second.join();
    return true;
}
int main() {
    using namespace litch_max;
    using namespace classic_chess;
    ClassicGame game;
    game.Reset();
    ClassicPosition position{};
    if (!game.Import(position))
        return 1;
    static SearchWorkspace primary;
    static ParallelSearchWorkspace coordination;
    // Byte storage can instead come from a platform lease. Only the queried
    // compact size is used; this example reserves a portable upper bound.
    alignas(16) static std::array<std::byte, sizeof(SearchWorkspace)> secondary;
    SearchConfig config;
    config.algorithm = SearchAlgorithm::Esp32RustChess;
    config.evaluationBackend = EvaluationBackend::Nnue;
    config.maxDepth = 5;
    config.maxNodes = 32768;
    config.preliminaryRoot = true;
    config.firstRootNodeReserve = 16384;
    ParallelSearchOptions options{secondary.data(), SearchWorkspace::RustSearchRequiredBytes(),
                                  RunPair};
    ParallelSearchReceipt receipt;
    const auto result = coordination.Run(primary, position, config, options, &receipt);
    std::cout << "available=" << result.available
              << " common depth=" << unsigned(receipt.commonDepth) << " nodes=" << result.nodes
              << " parallel=" << receipt.usedParallel << '\n';
    return result.available || result.terminal ? 0 : 1;
}
