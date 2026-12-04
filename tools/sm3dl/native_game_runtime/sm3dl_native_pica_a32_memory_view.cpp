#include "oot3d_native_pica_submission.h"

#include "oot3d_native_a32_memory.h"
#include <algorithm>

namespace Oot3dNativeGame {

Oot3dPicaPhysicalMemoryView::Oot3dPicaPhysicalMemoryView(
    const NativeA32Memory& memory,
    std::vector<Oot3dPicaPhysicalMemoryRegion> regions)
    : Oot3dPicaPhysicalMemoryView(
          std::move(regions),
          [&memory](uint32_t address, size_t size) {
              return memory.SynchronousReadView(address, size);
          },
          [&memory](uint32_t address, size_t size) {
              return memory.RangeWriteGeneration(address, size);
          },
          [&memory](uint32_t address, size_t size) {
              return memory.IsMapped(address, size);
          },
          true) {
    mNativeMemory = &memory;
}

std::span<const uint8_t> Oot3dPicaPhysicalMemoryView::NativeReadView(
    uint32_t guestAddress, size_t size) const {
    return mNativeMemory->SynchronousReadView(guestAddress, size);
}

std::optional<uint64_t>
Oot3dPicaPhysicalMemoryView::NativeRangeWriteGeneration(
    uint32_t guestAddress, size_t size) const noexcept {
    return mNativeMemory->RangeWriteGeneration(guestAddress, size);
}

std::optional<uint64_t>
Oot3dPicaPhysicalMemoryView::RangeWriteGeneration(uint32_t physicalAddress,
                                                  size_t size) const {
    if (mNativeMemory != nullptr && !mHasPhysicalAliases) [[likely]] {
        if (size == 0U) [[unlikely]] {
            return std::nullopt;
        }
        for (const auto& region : mValidRegions) {
            const uint32_t offset =
                physicalAddress - region.PhysicalBaseAddress;
            if (offset < region.Size && size <= region.Size - offset) {
                const auto generation = mNativeMemory->RangeWriteGeneration(
                    region.GuestBaseAddress + offset, size);
                return (generation && *generation) ? generation : std::nullopt;
            }
        }
        return std::nullopt;
    }
    if (!mWriteGeneration) return std::nullopt;
    std::optional<uint64_t> generation;
    const bool certified = ForEachGuestAlias(
        physicalAddress, size, [&](uint32_t guest, size_t bytes) {
            const auto alias =
                mNativeMemory != nullptr
                    ? mNativeMemory->RangeWriteGeneration(guest, bytes)
                    : mWriteGeneration(guest, bytes);
            if (!alias || !*alias || (generation && *generation != *alias)) {
                return false;
            }
            generation = alias;
            return true;
        });
    // Providers may use independent opaque tokens for aliases. Unequal tokens
    // cannot be reduced with max/hash into a collision-free certificate.
    return certified ? generation : std::nullopt;
}

bool Oot3dPicaPhysicalMemoryView::NativeIsMapped(
    uint32_t guestAddress, size_t size) const noexcept {
    return mNativeMemory->IsMapped(guestAddress, size);
}

bool Oot3dPicaPhysicalMemoryView::SynchronizeGuestWrite(
    NativeA32Memory& memory, uint32_t guestAddress, size_t size) const {
    const uint64_t end = uint64_t{guestAddress} + size;
    for (const auto& region : mRegions) {
        const uint64_t low = std::max<uint64_t>(guestAddress, region.GuestBaseAddress);
        const uint64_t high = std::min(end, uint64_t{region.GuestBaseAddress} + region.Size);
        if (low >= high) continue;
        const size_t count = static_cast<size_t>(high - low);
        const uint32_t physical = region.PhysicalBaseAddress +
                                  static_cast<uint32_t>(low - region.GuestBaseAddress);
        const auto source = memory.SynchronousReadView(static_cast<uint32_t>(low), count);
        if (source.size() != count) return false;
        NativeA32Memory::RangeWatchSuppression materialization(memory);
        if (!ForEachGuestAlias(physical, count, [&](uint32_t alias, size_t) {
                return alias == low || memory.WriteHostBytes(alias, source);
            })) return false;
    }
    return true;
}

} // namespace Oot3dNativeGame
