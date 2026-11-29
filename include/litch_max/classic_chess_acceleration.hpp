#pragma once

#include <cstdint>

namespace litch_max::classic_chess {

enum class PieStatus : uint8_t { Unavailable, Untested, Testing, Ready, Failed };

// Read the optional ESP32-S3 kernel self-test result for core 0 or 1.
// Reading the status does not execute a coprocessor instruction.
PieStatus NnuePieStatus(unsigned core);
// Latch a known hardware qualification failure until reset. Safe to call
// while another task is searching. Its next kernel dispatch falls back.
void DisableNnuePie(unsigned core);

// Admit the calling pinned task for this scope. Other callers keep scalar
// evaluation. The first scope on a core verifies the two accelerator kernels.
class NnuePieTaskScope {
public:
    explicit NnuePieTaskScope(bool requested = true);
    ~NnuePieTaskScope();
    NnuePieTaskScope(const NnuePieTaskScope&) = delete;
    NnuePieTaskScope& operator=(const NnuePieTaskScope&) = delete;

private:
    int core_ = -1;
};

} // namespace litch_max::classic_chess
