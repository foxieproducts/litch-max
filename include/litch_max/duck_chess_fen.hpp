// SPDX-License-Identifier: MPL-2.0
// Copyright (c) Foxie Products, LLC
#pragma once

#include <cstdint>
#include <cstring>
#include <string_view>

#include "litch_max/fen_constants.hpp"

namespace litch_max {

// Build a six-field FEN one rank at a time without rescanning the prefix.
class DuckChessFen final {
public:
    DuckChessFen() = default;
    explicit DuckChessFen(std::string_view fen) { (void)Assign(fen); }

    const char* CStr() const { return text_; }
    std::string_view View() const { return {text_, size_}; }
    std::size_t Size() const { return size_; }
    bool Empty() const { return size_ == 0; }
    void Clear() { size_ = 0; text_[0] = '\0'; }

    [[nodiscard]] bool Assign(std::string_view fen) { return Write(0, fen); }
    [[nodiscard]] bool Append(std::string_view field) { return Write(size_, field); }
    [[nodiscard]] bool PushBack(char c) {
        if (size_ == sizeof(text_) - 1 || c == '\0') return false;
        text_[size_++] = c;
        text_[size_] = '\0';
        return true;
    }

private:
    bool Write(std::size_t offset, std::string_view text) {
        if (text.size() >= sizeof(text_) - offset || text.find('\0') != text.npos) return false;
        if (!text.empty()) std::memmove(text_ + offset, text.data(), text.size());
        size_ = static_cast<std::uint8_t>(offset + text.size());
        text_[size_] = '\0';
        return true;
    }

    static_assert(FEN_BUFFER_CAPACITY - 1 <= UINT8_MAX);
    char text_[FEN_BUFFER_CAPACITY]{};
    std::uint8_t size_ = 0;
};

} // namespace litch_max
