#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace Fast::Renderer3ds {

// Non-owning view of a 0x300-word PICA register file stored in 24 pages of
// 32 words (128 bytes/page). Slot 0 of Base is permanently all-zero.
struct PicaPagedRegisterView {
    static constexpr size_t RegisterCount = 0x300U;
    static constexpr size_t PageSize = 32U;
    static constexpr size_t PageShift = 5U;
    static constexpr size_t PageMask = PageSize - 1U;
    static constexpr size_t PageCount = RegisterCount / PageSize;
    // Returned by PageIdentity for mutable private slabs that cannot be cached
    // by identity alone.
    static constexpr uint64_t UncacheablePageIdentity = ~uint64_t{0};

    const uint32_t* Base = nullptr;
    const uint16_t* Slots = nullptr;
    // Non-zero when Base points into an immutable pooled slab; 0 for private
    // mutable slabs or empty views.
    uint64_t ImmutableSlabId = 0U;

    [[nodiscard]] bool Valid() const noexcept {
        return Base != nullptr && Slots != nullptr;
    }

    [[nodiscard]] constexpr size_t size() const noexcept {
        return RegisterCount;
    }

    [[nodiscard]] uint32_t operator[](size_t index) const noexcept {
        return Base[(size_t{Slots[index >> PageShift]} << PageShift) |
                    (index & PageMask)];
    }

    [[nodiscard]] std::span<const uint32_t, PageSize> Page(
        size_t page) const noexcept {
        return std::span<const uint32_t, PageSize>(
            Base + (size_t{Slots[page]} << PageShift), PageSize);
    }

    [[nodiscard]] uint64_t PageIdentity(size_t page) const noexcept {
        const uint16_t slot = Slots[page];
        if (slot == 0U) {
            return 0U;
        }
        return ImmutableSlabId != 0U
                   ? ((ImmutableSlabId << 16U) | uint64_t{slot})
                   : UncacheablePageIdentity;
    }
};

} // namespace Fast::Renderer3ds
