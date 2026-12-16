#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace litch_max::classic_chess {

// Search-path identity, including side, effective en-passant and castling.
// It intentionally differs from the public/book PositionKey format.
bool TryRepetitionKey(const char* fen, uint64_t& out) noexcept;

// Caller-owned immutable history before the current root, oldest first.
class RepetitionHistory {
public:
    static constexpr size_t CAPACITY = 100U;

    void Clear() noexcept { m_size = 0U; m_singleFilter.fill(0U); m_duplicateFilter.fill(0U); }
    bool TryAddFen(const char* fen) noexcept;
    bool AddKey(uint64_t key) noexcept;
    size_t Size() const noexcept { return m_size; }
    uint64_t Signature() const noexcept;
    bool HasOne(uint64_t key) const noexcept;
    bool HasTwo(uint64_t key) const noexcept;

private:
    std::array<uint64_t, CAPACITY> m_keys{};
    std::array<uint64_t, 2U> m_singleFilter{};
    std::array<uint64_t, 2U> m_duplicateFilter{};
    size_t m_size = 0U;
};

} // namespace litch_max::classic_chess
