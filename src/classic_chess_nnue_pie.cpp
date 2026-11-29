#include "classic_chess_nnue_pie.hpp"
#include "litch_max/classic_chess_acceleration.hpp"

#if defined(LITCH_MAX_HAS_S3_PIE)
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <array>
#include <atomic>
#include <cstddef>

namespace litch_max::classic_chess::nnue::pie {
namespace {

constexpr unsigned kLanes = 128;
constexpr unsigned kBlocks = kLanes / 16;
constexpr unsigned kUntested = static_cast<unsigned>(PieStatus::Untested);
std::atomic<unsigned> status[2]{{kUntested}, {kUntested}};
std::atomic<TaskHandle_t> owners[2]{};

// Ported from Jan Blaha's MIT-licensed nnue-core/src/pie.rs. The Espressif
// FreeRTOS coprocessor-disabled handler acquires CP3 on first use. Writing
// CPENABLE here would bypass ownership transfer for the previous task.
// Keep these leaf kernels out of compiler-generated hardware loops.
__attribute__((noinline)) void Replace128(int16_t* accumulator, const int8_t* removed,
                                         const int8_t* added) {
    int16_t* destination = accumulator;
    asm volatile(
        "ee.zero.q q7\n"
        "loopnez %[blocks], 1f\n"
        "ee.vld.128.ip q0, %[src], 16\n"
        "ee.vld.128.ip q1, %[src], 16\n"
        "ee.vld.128.ip q2, %[removed], 16\n"
        "ee.vcmp.lt.s8 q3, q2, q7\n"
        "ee.vzip.8 q2, q3\n"
        "ee.vsubs.s16 q0, q0, q2\n"
        "ee.vsubs.s16 q1, q1, q3\n"
        "ee.vld.128.ip q4, %[added], 16\n"
        "ee.vcmp.lt.s8 q5, q4, q7\n"
        "ee.vzip.8 q4, q5\n"
        "ee.vadds.s16 q0, q0, q4\n"
        "ee.vadds.s16 q1, q1, q5\n"
        "ee.vst.128.ip q0, %[dst], 16\n"
        "ee.vst.128.ip q1, %[dst], 16\n"
        "1:\n"
        : [src] "+&a"(accumulator), [dst] "+&a"(destination),
          [removed] "+&a"(removed), [added] "+&a"(added)
        : [blocks] "a"(kBlocks)
        : "memory");
}

__attribute__((noinline)) int32_t Dot128(const int16_t* accumulator, const int8_t* weights) {
    alignas(16) static constexpr int16_t qa = 127;
    int32_t sum;
    unsigned savedShift;
    asm volatile(
        "ee.zero.q q7\n"
        "ee.vldbc.16 q6, %[qa]\n"
        "ee.zero.accx\n"
        "rsr.sar %[shift]\n"
        "ssai 0\n"
        "loopnez %[blocks], 1f\n"
        "ee.vld.128.ip q0, %[acc], 16\n"
        "ee.vld.128.ip q1, %[acc], 16\n"
        "ee.vmax.s16 q0, q0, q7\n"
        "ee.vmin.s16 q0, q0, q6\n"
        "ee.vmax.s16 q1, q1, q7\n"
        "ee.vmin.s16 q1, q1, q6\n"
        "ee.vld.128.ip q2, %[weights], 16\n"
        "ee.vcmp.lt.s8 q3, q2, q7\n"
        "ee.vzip.8 q2, q3\n"
        "ee.vmul.s16 q2, q0, q2\n"
        "ee.vmul.s16 q3, q1, q3\n"
        "ee.vmulas.s16.accx q0, q2\n"
        "ee.vmulas.s16.accx q1, q3\n"
        "1:\n"
        "rur.accx_0 %[sum]\n"
        "wsr.sar %[shift]\n"
        : [acc] "+&a"(accumulator), [weights] "+&a"(weights), [sum] "=a"(sum),
          [shift] "=&a"(savedShift)
        : [blocks] "a"(kBlocks), [qa] "a"(&qa)
        : "memory");
    return sum;
}

constexpr std::array<int8_t, kLanes> TestRow(unsigned stride, unsigned offset) {
    std::array<int8_t, kLanes> row{};
    for (unsigned i = 0; i < kLanes; ++i) {
        row[i] = static_cast<int8_t>(static_cast<int>((stride * i + offset) % 256) - 128);
    }
    return row;
}

// Probe flash-backed signed rows, aligned in-place RAM updates, clipping at
// both endpoints, and negative/positive reductions, before touching user data.
__attribute__((noinline)) bool SelfTest() {
    alignas(16) static constexpr auto removed = TestRow(151, 0);
    alignas(16) static constexpr auto added = TestRow(107, 255);
    constexpr int16_t boundary[] = {-8192, -1, 0, 1, 126, 127, 128, 8192};
    alignas(16) int16_t accumulator[kLanes];
    for (unsigned offset = 0; offset < 8; ++offset) {
        int32_t expected = 0;
        for (unsigned i = 0; i < kLanes; ++i) {
            const int value = boundary[(i + offset) % 8];
            accumulator[i] = static_cast<int16_t>(value);
            const int clipped = value < 0 ? 0 : (value > 127 ? 127 : value);
            expected += clipped * clipped * added[i];
        }
        if (Dot128(accumulator, added.data()) != expected) return false;
        Replace128(accumulator, removed.data(), added.data());
        for (unsigned i = 0; i < kLanes; ++i) {
            if (accumulator[i] != boundary[(i + offset) % 8] - removed[i] + added[i]) return false;
        }
    }
    return true;
}

int EnterTask() {
    // The scheduler's lazy exception handler requires a running task.
    // First CP3 use can pin a task, so leave unpinned callers on scalar.
    if (xPortInIsrContext() || xTaskGetSchedulerState() != taskSCHEDULER_RUNNING) return -1;
    const BaseType_t core = xTaskGetAffinity(nullptr);
    if (core != 0 && core != 1) return -1;
    auto& state = status[core];
    if (state.load(std::memory_order_relaxed) == static_cast<unsigned>(PieStatus::Failed)) return -1;
    TaskHandle_t vacant = nullptr;
    if (!owners[core].compare_exchange_strong(vacant, xTaskGetCurrentTaskHandle(),
                                              std::memory_order_relaxed)) return -1;
    unsigned initial = kUntested;
    if (state.compare_exchange_strong(initial, static_cast<unsigned>(PieStatus::Testing),
                                      std::memory_order_relaxed)) {
        const bool passed = SelfTest();
        unsigned testing = static_cast<unsigned>(PieStatus::Testing);
        state.compare_exchange_strong(testing, static_cast<unsigned>(passed ? PieStatus::Ready : PieStatus::Failed),
                                      std::memory_order_relaxed);
    }
    if (state.load(std::memory_order_relaxed) != static_cast<unsigned>(PieStatus::Ready)) {
        owners[core].store(nullptr, std::memory_order_relaxed);
        return -1;
    }
    return core;
}

bool Ready() {
    const unsigned core = xPortGetCoreID();
    const auto owner = owners[core].load(std::memory_order_relaxed);
    return owner != nullptr && status[core].load(std::memory_order_relaxed) == static_cast<unsigned>(PieStatus::Ready) &&
           !xPortInIsrContext() && owner == xTaskGetCurrentTaskHandle();
}

bool Aligned(const void* address) {
    return (reinterpret_cast<uintptr_t>(address) & 15U) == 0;
}

} // namespace

bool TryReplace(int16_t* accumulator, const int8_t* removed, const int8_t* added) {
    if (!Aligned(accumulator) || !Aligned(removed) || !Aligned(added) || !Ready()) return false;
    Replace128(accumulator, removed, added);
    return true;
}

bool TryDot(const int16_t* accumulator, const int8_t* weights, int32_t& sum) {
    if (!Aligned(accumulator) || !Aligned(weights) || !Ready()) return false;
    sum = Dot128(accumulator, weights);
    return true;
}

} // namespace litch_max::classic_chess::nnue::pie
#endif

namespace litch_max::classic_chess {

PieStatus NnuePieStatus(unsigned core) {
#if defined(LITCH_MAX_HAS_S3_PIE)
    if (core < 2) return static_cast<PieStatus>(nnue::pie::status[core].load(std::memory_order_relaxed));
#else
    (void)core;
#endif
    return PieStatus::Unavailable;
}

void DisableNnuePie(unsigned core) {
#if defined(LITCH_MAX_HAS_S3_PIE)
    if (core < 2) nnue::pie::status[core].store(static_cast<unsigned>(PieStatus::Failed), std::memory_order_relaxed);
#else
    (void)core;
#endif
}

NnuePieTaskScope::NnuePieTaskScope(bool requested) {
#if defined(LITCH_MAX_HAS_S3_PIE)
    if (requested) core_ = nnue::pie::EnterTask();
#else
    (void)requested;
#endif
}

NnuePieTaskScope::~NnuePieTaskScope() {
#if defined(LITCH_MAX_HAS_S3_PIE)
    if (core_ >= 0) nnue::pie::owners[core_].store(nullptr, std::memory_order_relaxed);
#endif
}

} // namespace litch_max::classic_chess
