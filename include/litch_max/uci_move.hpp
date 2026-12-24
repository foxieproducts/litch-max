// SPDX-License-Identifier: MPL-2.0
// Copyright (c) Foxie Products, LLC
#pragma once

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string_view>

namespace litch_max {

// Owns four square characters, an optional promotion and the terminator.
// TryParseUciMove checks the notation. The buffer never accepts a truncated move.
class UciMove final {
public:
    UciMove() = default;
    explicit UciMove(std::string_view move) { (void)Assign(move); }

    const char* CStr() const { return text_; }
    std::string_view View() const { return text_; }
    std::size_t Size() const { return View().size(); }
    bool Empty() const { return text_[0] == '\0'; }
    void Clear() { text_[0] = '\0'; }

    [[nodiscard]] bool Assign(std::string_view text) { return Write(0, text); }
    [[nodiscard]] bool Append(std::string_view text) { return Write(Size(), text); }

    // For callers combining square strings. Engine move generation uses
    // TryFormatUciMove, without printf or a dependency on a formatting library.
    [[nodiscard]] bool Format(const char* format, ...) {
        if (!format) return false;
        char result[sizeof(text_)];
        std::va_list args;
        va_start(args, format);
        const int size = std::vsnprintf(result, sizeof(result), format, args);
        va_end(args);
        return size >= 0 && static_cast<std::size_t>(size) < sizeof(result) &&
               Assign({result, static_cast<std::size_t>(size)});
    }

    bool Equals(std::string_view other) const { return View() == other; }
    bool operator==(std::string_view other) const { return Equals(other); }
    bool operator!=(std::string_view other) const { return !Equals(other); }
    bool operator==(const char* other) const { return other ? Equals(other) : Empty(); }
    bool operator!=(const char* other) const { return !(*this == other); }
    bool operator==(const UciMove& other) const { return Equals(other.View()); }
    bool operator!=(const UciMove& other) const { return !(*this == other); }

private:
    bool Write(std::size_t offset, std::string_view text) {
        if (text.size() >= sizeof(text_) - offset || text.find('\0') != text.npos) return false;
        if (!text.empty()) std::memmove(text_ + offset, text.data(), text.size());
        text_[offset + text.size()] = '\0';
        return true;
    }

    char text_[6]{};
};

} // namespace litch_max
