#pragma once

#include <cstdint>

// The Xtensa implementation depends on the audited IDF FreeRTOS coprocessor
// handler. Other targets and ordinary builds have no runtime dispatch cost.
#if defined(LITCH_MAX_ENABLE_S3_PIE) && LITCH_MAX_ENABLE_S3_PIE && defined(__XTENSA__) && __has_include("sdkconfig.h")
#include "sdkconfig.h"
#include "esp_idf_version.h"
#if defined(CONFIG_IDF_TARGET_ESP32S3) && ESP_IDF_VERSION == ESP_IDF_VERSION_VAL(4, 4, 7)
#define LITCH_MAX_HAS_S3_PIE 1
#endif
#endif

namespace litch_max::classic_chess::nnue::pie {

// Both kernels process 128 lanes. A false return leaves the caller's output
// untouched so it can use the scalar implementation.
#if defined(LITCH_MAX_HAS_S3_PIE)
bool TryReplace(int16_t* accumulator, const int8_t* removed, const int8_t* added);
bool TryDot(const int16_t* accumulator, const int8_t* weights, int32_t& sum);
#else
inline bool TryReplace(int16_t*, const int8_t*, const int8_t*) { return false; }
inline bool TryDot(const int16_t*, const int8_t*, int32_t&) { return false; }
#endif

} // namespace litch_max::classic_chess::nnue::pie
