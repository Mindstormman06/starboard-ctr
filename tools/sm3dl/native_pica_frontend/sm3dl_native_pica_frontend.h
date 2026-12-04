#pragma once

#include "fast/renderer3ds/pica_light_binding.h"
#include "fast/renderer3ds/pica_paged_register_view.h"
#include "fast/renderer3ds/pica_temporal_identity.h"

#include <array>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

#include <nlohmann/json_fwd.hpp>

namespace Oot3dNativeGame {

struct Oot3dPicaUninitializedTag final {};

// Shader programs are uploaded rarely and then referenced by every draw.
// Copy-on-write storage keeps each submitted packet as an immutable snapshot
// without copying the complete 16 KiB backing array on the hot draw path.
template <typename Value, size_t Size>
class Oot3dPicaSharedArray final {
  public:
    using Array = std::array<Value, Size>;

    Oot3dPicaSharedArray() : mStorage(std::make_shared<Storage>()) {}

    explicit Oot3dPicaSharedArray(Array values)
        : mStorage(std::make_shared<Storage>(std::move(values))) {}

    Oot3dPicaSharedArray& operator=(Array values) {
        mStorage = std::make_shared<Storage>(std::move(values));
        return *this;
    }

    [[nodiscard]] constexpr size_t size() const noexcept { return Size; }

    [[nodiscard]] const Value* data() const noexcept {
        return mStorage->Values.data();
    }

    [[nodiscard]] Value* data() {
        MakeMutable();
        return mStorage->Values.data();
    }

    [[nodiscard]] const Value& operator[](size_t index) const noexcept {
        return mStorage->Values[index];
    }

    [[nodiscard]] Value& operator[](size_t index) {
        MakeMutable();
        return mStorage->Values[index];
    }

    [[nodiscard]] const Array& Values() const noexcept {
        return mStorage->Values;
    }

    // Monotonic within the process and changed before every possible write.
    // It is an exact mutation identity, not a content hash.
    [[nodiscard]] uint64_t MutationIdentity() const noexcept {
        return mStorage->MutationIdentity;
    }

  private:
    struct Storage final {
        Array Values{};
        uint64_t MutationIdentity = NextMutationIdentity();

        Storage() = default;
        explicit Storage(Array values) : Values(std::move(values)) {}
    };

    static uint64_t NextMutationIdentity() noexcept {
        static std::atomic<uint64_t> next{1U};
        return next.fetch_add(1U, std::memory_order_relaxed);
    }

    void MakeMutable() {
        if (mStorage.use_count() != 1) {
            mStorage = std::make_shared<Storage>(mStorage->Values);
        } else {
            mStorage->MutationIdentity = NextMutationIdentity();
        }
    }

    std::shared_ptr<Storage> mStorage;
};

struct Oot3dPicaHardwareRegisterWrite {
    uint32_t Offset = 0;
    uint32_t PhysicalAddress = 0;
    uint32_t Value = 0;
};

enum class Oot3dGspCommandId : uint8_t {
    RequestDma = 0,
    SubmitCommandList = 1,
    MemoryFill = 2,
    DisplayTransfer = 3,
    TextureCopy = 4,
    CacheFlush = 5,
};

enum class Oot3dPicaInterruptId : uint8_t {
    Psc0 = 0,
    Psc1 = 1,
    Pdc0 = 2,
    Pdc1 = 3,
    Ppf = 4,
    P3d = 5,
    Dma = 6,
};

// Composition ownership is supplied by the native runtime at command-list
// submission time. It is intentionally independent from shaders, textures,
// and render-target addresses so renderer extensions can respect the native
// scene/UI boundary without asset-specific classification.
enum class Oot3dPicaCompositionDomain : uint8_t {
    Unknown = 0,
    Scene = 1,
    Ui = 2,
};

// Draw ordering inside the scene remains a native composition concern, not a
// material heuristic. Unknown is a first-class value for native paths whose
// ownership boundary has not been demonstrated yet.
enum class Oot3dPicaCompositionLayer : uint8_t {
    Unknown = 0,
    OpaqueWorld = 1,
    TransparentWorld = 2,
    Atmosphere = 3,
    Ui = 4,
};

enum class Oot3dPicaCompositionProvenance : uint8_t {
    Unknown = 0,
    NativeCmbDrawPass = 1,
    NativeControlFlow = 2,
    NativeUiLifecycle = 3,
};

struct Oot3dPicaCompositionAttribution {
    Oot3dPicaCompositionLayer Layer =
        Oot3dPicaCompositionLayer::Unknown;
    Oot3dPicaCompositionProvenance Provenance =
        Oot3dPicaCompositionProvenance::Unknown;
    uint32_t SourcePc = 0;
    uint32_t NativeValue = 0;
    bool NativeProjectedShadow = false;
    bool NativeActorGeometry = false;
    uint64_t NativeActorIdentity = 0;
    // Renderer3ds::PicaCompositionAttribution::IsolatedLighting.
    bool IsolatedLighting = false;
    Fast::Renderer3ds::PicaTemporalIdentity TemporalIdentity;
    // Transient command destination, used ONLY to derive the source-relative
    // trigger offset. Cleared before publishing a draw packet.
    uint32_t TemporalPacketBeginAddress = 0;

    bool operator==(const Oot3dPicaCompositionAttribution&) const = default;
};

// Absolute guest-memory byte range emitted by one demonstrated native pass.
// The end is exclusive. Ranges are attached to exactly one subsequent GSP
// command-list submission and never inferred from the resulting PICA state.
struct Oot3dPicaCommandListCompositionSpan {
    uint32_t BeginAddress = 0;
    uint32_t EndAddress = 0;
    Oot3dPicaCompositionAttribution Attribution;
    Fast::Renderer3ds::PicaNativeLightBinding LightBinding;
};

class Oot3dPicaCommandListCompositionProvider {
  public:
    virtual ~Oot3dPicaCommandListCompositionProvider() = default;
    virtual bool TakeCommandListCompositionSpans(
        uint32_t commandListAddress, uint32_t commandListSize,
        std::vector<Oot3dPicaCommandListCompositionSpan>& spans,
        std::string* error = nullptr) = 0;
};

struct Oot3dGspCommandPacket {
    uint32_t Control = 0;
    std::array<uint32_t, 7> Parameters{};
};

struct Oot3dPicaDisplayTransfer {
    uint32_t InputAddress = 0;
    uint32_t OutputAddress = 0;
    uint32_t InputSize = 0;
    uint32_t OutputSize = 0;
    uint32_t Flags = 0;
    // Nonzero selects the raw TextureCopy operation of the same GSP engine.
    // InputSize/OutputSize then contain native width/gap pairs, not extents.
    uint32_t TextureCopyBytes = 0;
};

struct Oot3dPicaMemoryFill {
    uint32_t StartAddress = 0;
    uint32_t EndAddress = 0;
    uint32_t Value = 0;
    uint16_t Control = 0;
};

struct Oot3dPicaMemoryFillCommand {
    std::array<Oot3dPicaMemoryFill, 2> Fills{};
};

struct Oot3dPicaRegisterWrite {
    uint32_t CommandListAddress = 0;
    uint32_t CommandListOffsetWords = 0;
    uint16_t RegisterId = 0;
    uint8_t ParameterMask = 0;
    bool RegisterSupported = false;
    uint32_t Value = 0;
    uint32_t FinalValue = 0;
};

// Pooled bump-allocated copy-on-write paged array for per-draw PICA state
// (register file: 24 pages x 32 words = 128 B/page; float uniforms: 24 pages
// x 4 rows = 64 B/page).
//
// Each draw packet holds a 72-byte handle (base pointer, one shared_ptr to the
// backing slab, and 24 uint16_t slot indices). Slot 0 of every slab is
// permanently all-zero, so default-constructed handles point to a static zero
// page with zero allocations and branchless reads:
//   mBase[(mSlots[index >> PageShift] << PageShift) | (index & PageMask)].
//
// Pooled slabs (1024 pages each) are recycled through a thread-safe free list
// when their last draw packet is destroyed. Slots inside a pooled slab are
// written once before publication and never mutated afterward; mutating a page
// on a pooled handle allocates a new disjoint slot atomically via CAS.
template <typename Value, size_t Size, size_t PageSize>
class Oot3dPicaPagedArray final {
  public:
    static_assert((Size % PageSize) == 0U);
    static_assert((PageSize & (PageSize - 1U)) == 0U);
    static_assert(std::is_trivially_copyable_v<Value>);

    static constexpr size_t ElementCount = Size;
    static constexpr size_t PageElements = PageSize;
    static constexpr size_t PageCount = Size / PageSize;
    static constexpr size_t PageShift = static_cast<size_t>(std::countr_zero(PageSize));
    static constexpr size_t PageMask = PageSize - 1U;
    static constexpr uint32_t PoolSlabCapacity = 1024U;
    static constexpr uint32_t PrivateSlabCapacity = static_cast<uint32_t>(PageCount + 1U);

    using Array = std::array<Value, Size>;
    using Page = std::array<Value, PageSize>;

  private:
    struct Slab {
        uint64_t Id = 0;
        uint32_t Capacity = 0;
        bool Pooled = false;
        std::atomic<uint32_t> NextSlot{1U};
        Page* Pages = nullptr;

        [[nodiscard]] uint32_t TryAllocateSlots(uint32_t count) noexcept {
            uint32_t current = NextSlot.load(std::memory_order_relaxed);
            while (current + count <= Capacity) {
                if (NextSlot.compare_exchange_weak(
                        current, current + count, std::memory_order_relaxed)) {
                    return current;
                }
            }
            return Capacity;
        }

        [[nodiscard]] uint32_t TryAllocateSlot() noexcept {
            return TryAllocateSlots(1U);
        }
    };

    static constexpr uint32_t Popcount24(uint32_t x) noexcept {
        x -= (x >> 1U) & 0x55555555U;
        x = (x & 0x33333333U) + ((x >> 2U) & 0x33333333U);
        return (((x + (x >> 4U)) & 0x0F0F0F0FU) * 0x01010101U) >> 24U;
    }

    struct PooledSlab final : Slab {
        Page Storage[PoolSlabCapacity];
        PooledSlab() {
            this->Capacity = PoolSlabCapacity;
            this->Pooled = true;
            this->Pages = Storage;
            std::memset(Storage[0].data(), 0, sizeof(Page));
        }
    };

    struct PrivateSlab final : Slab {
        Page Storage[PrivateSlabCapacity];
        PrivateSlab() {
            this->Capacity = PrivateSlabCapacity;
            this->Pooled = false;
            this->Pages = Storage;
            std::memset(Storage[0].data(), 0, sizeof(Page));
        }
    };

    struct SlabPool final {
        std::mutex Mutex;
        std::vector<std::unique_ptr<PooledSlab>> Free;
        static constexpr size_t kMaximumPooled = 16U;

        static std::shared_ptr<SlabPool> Instance() {
            static auto pool = std::make_shared<SlabPool>();
            return pool;
        }
    };

    static uint64_t NextSlabId() noexcept {
        static std::atomic<uint64_t> next{1U};
        return next.fetch_add(1U, std::memory_order_relaxed);
    }

    static std::shared_ptr<Slab> AcquirePooledSlab() {
        auto pool = SlabPool::Instance();
        PooledSlab* raw = nullptr;
        {
            std::lock_guard guard(pool->Mutex);
            if (!pool->Free.empty()) {
                raw = pool->Free.back().release();
                pool->Free.pop_back();
            }
        }
        if (raw == nullptr) {
            raw = new PooledSlab();
        }
        raw->Id = NextSlabId();
        raw->NextSlot.store(1U, std::memory_order_relaxed);
        std::weak_ptr<SlabPool> weakPool = pool;
        return std::shared_ptr<Slab>(raw, [weakPool](Slab* base) {
            auto* pooled = static_cast<PooledSlab*>(base);
            if (auto livePool = weakPool.lock()) {
                std::lock_guard guard(livePool->Mutex);
                if (livePool->Free.size() < SlabPool::kMaximumPooled) {
                    livePool->Free.emplace_back(pooled);
                    return;
                }
            }
            delete pooled;
        });
    }

    static std::shared_ptr<Slab> AcquirePrivateSlab() {
        return std::shared_ptr<Slab>(new PrivateSlab(), [](Slab* base) {
            delete static_cast<PrivateSlab*>(base);
        });
    }

    inline static constexpr Page kZeroPage{};

  public:
    class const_iterator final {
      public:
        using value_type = Value;
        using difference_type = std::ptrdiff_t;
        using reference = const Value&;
        using pointer = const Value*;
        using iterator_category = std::forward_iterator_tag;

        const_iterator() = default;
        const_iterator(const Oot3dPicaPagedArray* owner, size_t index) noexcept
            : mOwner(owner), mIndex(index) {}

        [[nodiscard]] const Value& operator*() const noexcept { return (*mOwner)[mIndex]; }
        const_iterator& operator++() noexcept {
            ++mIndex;
            return *this;
        }
        const_iterator operator++(int) noexcept {
            const_iterator copy = *this;
            ++mIndex;
            return copy;
        }
        [[nodiscard]] bool operator==(const const_iterator& other) const noexcept {
            return mIndex == other.mIndex && mOwner == other.mOwner;
        }

      private:
        const Oot3dPicaPagedArray* mOwner = nullptr;
        size_t mIndex = 0;
    };

    // Read-transparent element proxy returned by non-const operator[].
    // Reading from a non-const draw packet never detaches or allocates a slab;
    // only mutating operations allocate a copy-on-write page.
    class MutableElement final {
      public:
        MutableElement(Oot3dPicaPagedArray& owner, size_t index) noexcept
            : mOwner(owner), mIndex(index) {}

        operator const Value&() const noexcept {
            return std::as_const(mOwner)[mIndex];
        }

        const Value& operator=(const Value& value) {
            Value& slot = mOwner.MutablePage(mIndex >> PageShift)[mIndex & PageMask];
            slot = value;
            return slot;
        }

        const Value& operator=(const MutableElement& other) {
            return *this = static_cast<const Value&>(other);
        }

        const Value& operator|=(const Value& value)
            requires std::is_integral_v<Value> {
            Value& slot = mOwner.MutablePage(mIndex >> PageShift)[mIndex & PageMask];
            slot |= value;
            return slot;
        }

        const Value& operator&=(const Value& value)
            requires std::is_integral_v<Value> {
            Value& slot = mOwner.MutablePage(mIndex >> PageShift)[mIndex & PageMask];
            slot &= value;
            return slot;
        }

        const Value& operator^=(const Value& value)
            requires std::is_integral_v<Value> {
            Value& slot = mOwner.MutablePage(mIndex >> PageShift)[mIndex & PageMask];
            slot ^= value;
            return slot;
        }

        const Value& operator+=(const Value& value)
            requires std::is_integral_v<Value> {
            Value& slot = mOwner.MutablePage(mIndex >> PageShift)[mIndex & PageMask];
            slot += value;
            return slot;
        }

        const Value& operator-=(const Value& value)
            requires std::is_integral_v<Value> {
            Value& slot = mOwner.MutablePage(mIndex >> PageShift)[mIndex & PageMask];
            slot -= value;
            return slot;
        }

        class MutableComponent final {
          public:
            MutableComponent(Oot3dPicaPagedArray& owner, size_t index, size_t sub) noexcept
                : mOwner(owner), mIndex(index), mSub(sub) {}

            operator float() const noexcept
                requires (!std::is_integral_v<Value>) {
                return std::as_const(mOwner)[mIndex][mSub];
            }

            float operator=(float value)
                requires (!std::is_integral_v<Value>) {
                float& slot =
                    mOwner.MutablePage(mIndex >> PageShift)[mIndex & PageMask][mSub];
                slot = value;
                return slot;
            }

            float operator=(const MutableComponent& other)
                requires (!std::is_integral_v<Value>) {
                return *this = static_cast<float>(other);
            }

            float operator*=(float value)
                requires (!std::is_integral_v<Value>) {
                float& slot =
                    mOwner.MutablePage(mIndex >> PageShift)[mIndex & PageMask][mSub];
                slot *= value;
                return slot;
            }

            float operator+=(float value)
                requires (!std::is_integral_v<Value>) {
                float& slot =
                    mOwner.MutablePage(mIndex >> PageShift)[mIndex & PageMask][mSub];
                slot += value;
                return slot;
            }

          private:
            Oot3dPicaPagedArray& mOwner;
            size_t mIndex = 0;
            size_t mSub = 0;
        };

        [[nodiscard]] MutableComponent operator[](size_t sub) noexcept
            requires (!std::is_integral_v<Value>) {
            return {mOwner, mIndex, sub};
        }

        [[nodiscard]] const auto& operator[](size_t sub) const noexcept
            requires (!std::is_integral_v<Value>) {
            return std::as_const(mOwner)[mIndex][sub];
        }

        [[nodiscard]] const auto* data() const noexcept
            requires (!std::is_integral_v<Value>) {
            return std::as_const(mOwner)[mIndex].data();
        }

        [[nodiscard]] constexpr size_t size() const noexcept
            requires (!std::is_integral_v<Value>) {
            return std::tuple_size_v<Value>;
        }

        [[nodiscard]] friend bool operator==(const MutableElement& lhs,
                                             const Value& rhs) noexcept {
            return static_cast<const Value&>(lhs) == rhs;
        }
        [[nodiscard]] friend bool operator==(const Value& lhs,
                                             const MutableElement& rhs) noexcept {
            return lhs == static_cast<const Value&>(rhs);
        }
        [[nodiscard]] friend bool operator==(const MutableElement& lhs,
                                             const MutableElement& rhs) noexcept {
            return static_cast<const Value&>(lhs) == static_cast<const Value&>(rhs);
        }

      private:
        Oot3dPicaPagedArray& mOwner;
        size_t mIndex = 0;
    };

    class Writer final {
      public:
        // Updates `target` in place to hold an immutable snapshot matching
        // `flat`, copying only the pages flagged in `dirtyMask` (cleared on
        // return) into the active pooled slab with one slot reservation per
        // draw. Reuses `target.mSlab` without refcount traffic when the active
        // slab did not roll over.
        void SnapshotInto(const Array& flat, uint32_t& dirtyMask,
                          Oot3dPicaPagedArray& target) {
            if (mSlab == nullptr) {
                ResetToNewSlab(flat);
                dirtyMask = 0U;
            } else if (dirtyMask != 0U) {
                const uint32_t needed = Popcount24(dirtyMask);
                uint32_t slot = mSlab->TryAllocateSlots(needed);
                if (slot >= mSlab->Capacity) {
                    ResetToNewSlab(flat);
                } else {
                    uint32_t mask = dirtyMask;
                    Page* const pages = mSlab->Pages;
                    const Value* const flatData = flat.data();
                    while (mask != 0U) {
                        const size_t page =
                            static_cast<size_t>(std::countr_zero(mask));
                        mask &= mask - 1U;
                        std::memcpy(pages[slot].data(),
                                    flatData + (page << PageShift),
                                    sizeof(Page));
                        mSlots[page] = static_cast<uint16_t>(slot);
                        ++slot;
                    }
                    mPagesCopied += needed;
                }
                dirtyMask = 0U;
            }
            if (target.mSlab.get() != mSlab.get()) {
                target.mBase = mSlab->Pages[0].data();
                target.mSlab = mSlab;
            }
            target.mSlots = mSlots;
        }

        [[nodiscard]] Oot3dPicaPagedArray Snapshot(const Array& flat,
                                                   uint32_t& dirtyMask) {
            Oot3dPicaPagedArray out;
            SnapshotInto(flat, dirtyMask, out);
            return out;
        }

        void Invalidate() noexcept {
            mSlab.reset();
            mSlots.fill(0U);
        }

        [[nodiscard]] uint64_t BytesCopied() const noexcept {
            return mPagesCopied * sizeof(Page);
        }

        void ResetBytesCopied() noexcept { mPagesCopied = 0U; }

      private:
        void ResetToNewSlab(const Array& flat) {
            mSlab = AcquirePooledSlab();
            mSlots.fill(0U);
            uint32_t nextSlot = 1U;
            Page* const pages = mSlab->Pages;
            const Value* const flatData = flat.data();
            for (size_t page = 0; page < PageCount; ++page) {
                const Value* src = flatData + (page << PageShift);
                if (std::memcmp(src, kZeroPage.data(), sizeof(Page)) != 0) {
                    std::memcpy(pages[nextSlot].data(), src, sizeof(Page));
                    mSlots[page] = static_cast<uint16_t>(nextSlot);
                    ++nextSlot;
                }
            }
            mSlab->NextSlot.store(nextSlot, std::memory_order_relaxed);
            mPagesCopied += static_cast<uint64_t>(nextSlot - 1U);
        }

        std::shared_ptr<Slab> mSlab;
        std::array<uint16_t, PageCount> mSlots{};
        uint64_t mPagesCopied = 0U;
    };

    Oot3dPicaPagedArray() = default;

    Oot3dPicaPagedArray(const Array& values) { *this = values; }

    Oot3dPicaPagedArray& operator=(const Array& values) {
        std::shared_ptr<Slab> slab;
        std::array<uint16_t, PageCount> slots{};
        for (size_t page = 0; page < PageCount; ++page) {
            const Value* src = values.data() + (page << PageShift);
            if (std::memcmp(src, kZeroPage.data(), sizeof(Page)) != 0) {
                if (slab == nullptr) {
                    slab = AcquirePrivateSlab();
                }
                const uint32_t slot = slab->NextSlot.fetch_add(1U, std::memory_order_relaxed);
                std::memcpy(slab->Pages[slot].data(), src, sizeof(Page));
                slots[page] = static_cast<uint16_t>(slot);
            }
        }
        if (slab == nullptr) {
            mBase = kZeroPage.data();
            mSlab.reset();
            mSlots.fill(0U);
        } else {
            mBase = slab->Pages[0].data();
            mSlab = std::move(slab);
            mSlots = slots;
        }
        return *this;
    }

    [[nodiscard]] constexpr size_t size() const noexcept { return Size; }
    [[nodiscard]] const_iterator begin() const noexcept { return {this, 0U}; }
    [[nodiscard]] const_iterator end() const noexcept { return {this, Size}; }

    [[nodiscard]] const Value& operator[](size_t index) const noexcept {
        return mBase[(size_t{mSlots[index >> PageShift]} << PageShift) |
                     (index & PageMask)];
    }

    [[nodiscard]] MutableElement operator[](size_t index) noexcept {
        return {*this, index};
    }

    [[nodiscard]] const Value& back() const noexcept { return (*this)[Size - 1U]; }
    [[nodiscard]] MutableElement back() noexcept { return {*this, Size - 1U}; }

    [[nodiscard]] const Value* PageData(size_t page) const noexcept {
        return mBase + (size_t{mSlots[page]} << PageShift);
    }

    [[nodiscard]] std::span<const Value, PageSize> PageSpan(size_t page) const noexcept {
        return std::span<const Value, PageSize>(PageData(page), PageSize);
    }

    [[nodiscard]] uint16_t PageSlot(size_t page) const noexcept { return mSlots[page]; }

    [[nodiscard]] uint64_t ImmutableSlabId() const noexcept {
        return (mSlab != nullptr && mSlab->Pooled) ? mSlab->Id : 0U;
    }

    [[nodiscard]] uint64_t PageIdentity(size_t page) const noexcept {
        const uint16_t slot = mSlots[page];
        if (slot == 0U) return 0U;
        return (mSlab != nullptr && mSlab->Pooled)
                   ? ((mSlab->Id << 16U) | uint64_t{slot})
                   : Fast::Renderer3ds::PicaPagedRegisterView::UncacheablePageIdentity;
    }

    // Reuses an already-allocated slot from the same immutable pooled slab
    // (for example, the submission queue's widescreen c87 row scale cache).
    void SetSameSlabSlot(size_t page, uint16_t slot) noexcept { mSlots[page] = slot; }

    [[nodiscard]] Page& MutablePage(size_t page) {
        if (mSlab != nullptr && !mSlab->Pooled && mSlab.use_count() == 1) {
            uint16_t slot = mSlots[page];
            if (slot == 0U) {
                slot = static_cast<uint16_t>(
                    mSlab->NextSlot.fetch_add(1U, std::memory_order_relaxed));
                std::memset(mSlab->Pages[slot].data(), 0, sizeof(Page));
                mSlots[page] = slot;
            }
            return mSlab->Pages[slot];
        }
        if (mSlab != nullptr && mSlab->Pooled) {
            const uint32_t slot = mSlab->TryAllocateSlot();
            if (slot < mSlab->Capacity) {
                std::memcpy(mSlab->Pages[slot].data(), PageData(page), sizeof(Page));
                mSlots[page] = static_cast<uint16_t>(slot);
                return mSlab->Pages[slot];
            }
        }
        // Detach into a fresh private slab so subsequent writes are in-place.
        std::shared_ptr<Slab> fresh = AcquirePrivateSlab();
        std::array<uint16_t, PageCount> newSlots{};
        for (size_t p = 0; p < PageCount; ++p) {
            if (mSlots[p] != 0U) {
                const uint32_t s = fresh->NextSlot.fetch_add(1U, std::memory_order_relaxed);
                std::memcpy(fresh->Pages[s].data(), PageData(p), sizeof(Page));
                newSlots[p] = static_cast<uint16_t>(s);
            }
        }
        if (newSlots[page] == 0U) {
            const uint32_t s = fresh->NextSlot.fetch_add(1U, std::memory_order_relaxed);
            std::memset(fresh->Pages[s].data(), 0, sizeof(Page));
            newSlots[page] = static_cast<uint16_t>(s);
        }
        mBase = fresh->Pages[0].data();
        mSlab = std::move(fresh);
        mSlots = newSlots;
        return mSlab->Pages[mSlots[page]];
    }

    void CopyTo(Array& out) const noexcept {
        const Value* const base = mBase;
        const auto slots = mSlots;
        Value* const dst = out.data();
        for (size_t page = 0; page < PageCount; ++page) {
            std::memcpy(dst + (page << PageShift),
                        base + (size_t{slots[page]} << PageShift),
                        sizeof(Page));
        }
    }

    [[nodiscard]] Array ToArray() const noexcept {
        Array out;
        CopyTo(out);
        return out;
    }

    [[nodiscard]] bool BitEquals(const Oot3dPicaPagedArray& other) const noexcept {
        for (size_t page = 0; page < PageCount; ++page) {
            const Value* a = PageData(page);
            const Value* b = other.PageData(page);
            if (a != b && std::memcmp(a, b, sizeof(Page)) != 0) {
                return false;
            }
        }
        return true;
    }

    [[nodiscard]] bool operator==(const Oot3dPicaPagedArray& other) const noexcept {
        for (size_t page = 0; page < PageCount; ++page) {
            const Value* a = PageData(page);
            const Value* b = other.PageData(page);
            if constexpr (std::is_integral_v<Value>) {
                if (a == b) continue;
                if (std::memcmp(a, b, sizeof(Page)) != 0) return false;
            } else {
                for (size_t i = 0; i < PageSize; ++i) {
                    if (!(a[i] == b[i])) return false;
                }
            }
        }
        return true;
    }

    [[nodiscard]] bool operator==(const Array& other) const noexcept {
        for (size_t page = 0; page < PageCount; ++page) {
            const Value* a = PageData(page);
            const Value* b = other.data() + (page << PageShift);
            if constexpr (std::is_integral_v<Value>) {
                if (std::memcmp(a, b, sizeof(Page)) != 0) return false;
            } else {
                for (size_t i = 0; i < PageSize; ++i) {
                    if (!(a[i] == b[i])) return false;
                }
            }
        }
        return true;
    }

    [[nodiscard]] friend bool operator==(const Array& lhs,
                                         const Oot3dPicaPagedArray& rhs) noexcept {
        return rhs == lhs;
    }

    operator Fast::Renderer3ds::PicaPagedRegisterView() const noexcept
        requires(std::is_same_v<Value, uint32_t> && Size == 0x300U && PageSize == 32U) {
        return {mBase, mSlots.data(), ImmutableSlabId()};
    }

  private:
    const Value* mBase = kZeroPage.data();
    std::shared_ptr<Slab> mSlab;
    std::array<uint16_t, PageCount> mSlots{};
};

using Oot3dPicaRegisterFile = Oot3dPicaPagedArray<uint32_t, 0x300, 32>;
using Oot3dPicaFloatUniformTable =
    Oot3dPicaPagedArray<std::array<float, 4>, 96, 4>;

struct Oot3dPicaShaderState {
    static constexpr size_t MaximumProgramWords = 4096;
    static constexpr size_t MaximumSwizzleWords = 4096;
    static constexpr size_t FloatUniformCount = 96;

    Oot3dPicaSharedArray<uint32_t, MaximumProgramWords> Program;
    Oot3dPicaSharedArray<uint32_t, MaximumSwizzleWords> Swizzles;
    Oot3dPicaFloatUniformTable FloatUniforms;
    std::array<std::array<uint8_t, 4>, 4> IntegerUniforms{};
    std::array<bool, 16> BooleanUniforms{};
    size_t ProgramWordCount = 0;
    size_t SwizzleWordCount = 0;
};

// Copy-on-write fixed-size array whose default state is a shared all-zero
// table represented by nullptr (no allocation, memset or refcount traffic
// while untouched).
template <typename Value, size_t Size>
class Oot3dPicaZeroDefaultArray final {
  public:
    using Array = std::array<Value, Size>;
    static_assert(std::is_trivially_copyable_v<Array>);

    Oot3dPicaZeroDefaultArray() = default;

    Oot3dPicaZeroDefaultArray(const Array& values) {
        *this = values;
    }

    Oot3dPicaZeroDefaultArray& operator=(const Array& values) {
        if (std::memcmp(&values, &kZero, sizeof(Array)) == 0) {
            mStorage.reset();
        } else {
            Mutable() = values;
        }
        return *this;
    }

    void ResetToZero() noexcept {
        if (mStorage != nullptr) {
            mStorage.reset();
        }
    }
    [[nodiscard]] bool IsZero() const noexcept { return mStorage == nullptr; }
    [[nodiscard]] bool SameStorage(
        const Oot3dPicaZeroDefaultArray& other) const noexcept {
        return mStorage == other.mStorage;
    }
    // 0 when untouched/zero; otherwise a monotonic process-wide identity
    // bumped before every mutable access.
    [[nodiscard]] uint64_t MutationIdentity() const noexcept {
        return mStorage != nullptr ? mStorage->MutationIdentity : 0U;
    }
    [[nodiscard]] static constexpr const Array& ZeroArray() noexcept {
        return kZero;
    }
    [[nodiscard]] constexpr size_t size() const noexcept { return Size; }

    [[nodiscard]] const Array& Values() const noexcept {
        return mStorage != nullptr ? mStorage->Values : kZero;
    }

    operator const Array&() const noexcept { return Values(); }

    [[nodiscard]] Array& Mutable() {
        if (mStorage == nullptr) {
            mStorage = std::make_shared<Storage>();
        } else if (mStorage.use_count() != 1) {
            mStorage = std::make_shared<Storage>(mStorage->Values);
        } else {
            mStorage->MutationIdentity = NextMutationIdentity();
        }
        return mStorage->Values;
    }

    [[nodiscard]] const Value* data() const noexcept { return Values().data(); }
    [[nodiscard]] Value* data() { return Mutable().data(); }
    [[nodiscard]] auto begin() const noexcept { return Values().begin(); }
    [[nodiscard]] auto end() const noexcept { return Values().end(); }
    [[nodiscard]] auto begin() { return Mutable().begin(); }
    [[nodiscard]] auto end() { return Mutable().end(); }

    [[nodiscard]] const Value& operator[](size_t index) const noexcept {
        return Values()[index];
    }

    [[nodiscard]] Value& operator[](size_t index) {
        return Mutable()[index];
    }

    [[nodiscard]] bool operator==(
        const Oot3dPicaZeroDefaultArray& other) const noexcept {
        if (mStorage == nullptr && other.mStorage == nullptr) {
            return true;
        }
        if constexpr (std::is_integral_v<Value>) {
            if (mStorage == other.mStorage) {
                return true;
            }
        }
        return Values() == other.Values();
    }

    [[nodiscard]] bool operator==(const Array& other) const noexcept {
        return Values() == other;
    }

    [[nodiscard]] friend bool operator==(
        const Array& lhs, const Oot3dPicaZeroDefaultArray& rhs) noexcept {
        return lhs == rhs.Values();
    }

  private:
    struct Storage final {
        Array Values{};
        uint64_t MutationIdentity = NextMutationIdentity();

        Storage() = default;
        explicit Storage(const Array& values) : Values(values) {}
    };

    static uint64_t NextMutationIdentity() noexcept {
        static std::atomic<uint64_t> next{1U};
        return next.fetch_add(1U, std::memory_order_relaxed);
    }

    inline static constexpr Array kZero{};
    std::shared_ptr<Storage> mStorage;
};

using Oot3dPicaFogLutState = Oot3dPicaZeroDefaultArray<uint32_t, 128>;

struct Oot3dPicaProcTexLutState {
    Oot3dPicaZeroDefaultArray<uint32_t, 128> Noise;
    Oot3dPicaZeroDefaultArray<uint32_t, 128> ColorMap;
    Oot3dPicaZeroDefaultArray<uint32_t, 128> AlphaMap;
    Oot3dPicaZeroDefaultArray<uint32_t, 256> Color;
    Oot3dPicaZeroDefaultArray<uint32_t, 256> ColorDifference;

    [[nodiscard]] bool IsAllZero() const noexcept {
        return Noise.IsZero() && ColorMap.IsZero() && AlphaMap.IsZero() &&
               Color.IsZero() && ColorDifference.IsZero();
    }
};

struct Oot3dPicaLightingLutState {
    static constexpr size_t TableCount = 24U;
    static constexpr size_t EntryCount = 256U;
    static constexpr size_t PackedEntryCount = TableCount * EntryCount;

    std::array<uint32_t, PackedEntryCount> PackedEntries{};
    uint64_t ContentHash = 0;
    bool ContentHashAvailable = false;

    [[nodiscard]] uint32_t& Entry(size_t table, size_t index) {
        return PackedEntries[table * EntryCount + index];
    }

    [[nodiscard]] const uint32_t& Entry(size_t table, size_t index) const {
        return PackedEntries[table * EntryCount + index];
    }
};

[[nodiscard]] uint64_t ComputeOot3dPicaLightingLutContentHash(
    const Oot3dPicaLightingLutState& state);

// The frontend state a draw packet is made of, by reference: a sink that
// keeps packets constructs one directly where it stores it.
struct Oot3dPicaDrawPacketSource {
    uint32_t CommandListAddress = 0;
    uint32_t CommandListOffsetWords = 0;
    Oot3dPicaCompositionDomain CompositionDomain =
        Oot3dPicaCompositionDomain::Unknown;
    Oot3dPicaCompositionAttribution Composition;
    // nullptr: the packet keeps its default light binding.
    const Fast::Renderer3ds::PicaNativeLightBinding* LightBinding = nullptr;
    bool Indexed = false;
    // Flat register file (owned by the frontend during SubmitDrawPacketSource)
    // for zero-copy composer reads; optional when PagedRegisters is set.
    const std::array<uint32_t, 0x300>* Registers = nullptr;
    // Pre-snapped paged register file (copied into the queued packet in 72 B).
    const Oot3dPicaRegisterFile* PagedRegisters = nullptr;
    const Oot3dPicaShaderState* VertexShader = nullptr;
    // Optional flat vertex float uniforms for zero-copy composer reads.
    const std::array<std::array<float, 4>, 96>* VertexFloatUniforms = nullptr;
    const Oot3dPicaShaderState* GeometryShader = nullptr;
    const Oot3dPicaFogLutState* FogLut = nullptr;
    const Oot3dPicaProcTexLutState* ProcTexLuts = nullptr;
    std::shared_ptr<const Oot3dPicaLightingLutState> LightingLuts;
    const std::array<std::array<float, 4>, 16>* DefaultAttributes = nullptr;
};

struct Oot3dPicaDrawPacket {
    Oot3dPicaDrawPacket() = default;

    explicit Oot3dPicaDrawPacket(const Oot3dPicaDrawPacketSource& source)
        : CommandListAddress(source.CommandListAddress),
          CommandListOffsetWords(source.CommandListOffsetWords),
          CompositionDomain(source.CompositionDomain),
          Composition(source.Composition),
          Indexed(source.Indexed),
          Registers(source.PagedRegisters != nullptr
                        ? *source.PagedRegisters
                        : Oot3dPicaRegisterFile(*source.Registers)),
          VertexShader(*source.VertexShader),
          GeometryShader(*source.GeometryShader),
          FogLut(*source.FogLut),
          ProcTexLuts(*source.ProcTexLuts),
          LightingLuts(source.LightingLuts),
          DefaultAttributes(*source.DefaultAttributes) {
        if (source.LightBinding != nullptr) [[unlikely]] {
            LightBinding = *source.LightBinding;
        }
    }

    Oot3dPicaDrawPacket(
        uint32_t commandListAddress, uint32_t commandListOffsetWords,
        Oot3dPicaCompositionDomain compositionDomain,
        Oot3dPicaCompositionAttribution composition, bool indexed,
        const Oot3dPicaRegisterFile& registers,
        const Oot3dPicaShaderState& vertexShader,
        const Oot3dPicaShaderState& geometryShader,
        const Oot3dPicaFogLutState& fogLut,
        const Oot3dPicaProcTexLutState& procTexLuts,
        std::shared_ptr<const Oot3dPicaLightingLutState> lightingLuts,
        const std::array<std::array<float, 4>, 16>& defaultAttributes)
        : CommandListAddress(commandListAddress),
          CommandListOffsetWords(commandListOffsetWords),
          CompositionDomain(compositionDomain), Composition(composition),
          Indexed(indexed), Registers(registers), VertexShader(vertexShader),
          GeometryShader(geometryShader), FogLut(fogLut),
          ProcTexLuts(procTexLuts), LightingLuts(std::move(lightingLuts)),
          DefaultAttributes(defaultAttributes) {}

    Oot3dPicaDrawPacket(
        uint32_t commandListAddress, uint32_t commandListOffsetWords,
        Oot3dPicaCompositionDomain compositionDomain,
        Oot3dPicaCompositionAttribution composition, bool indexed,
        const std::array<uint32_t, 0x300>& registers,
        const Oot3dPicaShaderState& vertexShader,
        const Oot3dPicaShaderState& geometryShader,
        const Oot3dPicaFogLutState& fogLut,
        const Oot3dPicaProcTexLutState& procTexLuts,
        std::shared_ptr<const Oot3dPicaLightingLutState> lightingLuts,
        const std::array<std::array<float, 4>, 16>& defaultAttributes)
        : CommandListAddress(commandListAddress),
          CommandListOffsetWords(commandListOffsetWords),
          CompositionDomain(compositionDomain), Composition(composition),
          Indexed(indexed), Registers(registers), VertexShader(vertexShader),
          GeometryShader(geometryShader), FogLut(fogLut),
          ProcTexLuts(procTexLuts), LightingLuts(std::move(lightingLuts)),
          DefaultAttributes(defaultAttributes) {}

    uint32_t CommandListAddress = 0;
    uint32_t CommandListOffsetWords = 0;
    Oot3dPicaCompositionDomain CompositionDomain =
        Oot3dPicaCompositionDomain::Unknown;
    Oot3dPicaCompositionAttribution Composition;
    Fast::Renderer3ds::PicaNativeLightBinding LightBinding;
    bool Indexed = false;
    Oot3dPicaRegisterFile Registers;
    Oot3dPicaShaderState VertexShader;
    Oot3dPicaShaderState GeometryShader;
    Oot3dPicaFogLutState FogLut;
    Oot3dPicaProcTexLutState ProcTexLuts;
    std::shared_ptr<const Oot3dPicaLightingLutState> LightingLuts;
    std::array<std::array<float, 4>, 16> DefaultAttributes{};
};

class Oot3dPicaPacketSink {
  public:
    virtual ~Oot3dPicaPacketSink() = default;
    virtual bool SubmitHardwareRegisterWrite(
        const Oot3dPicaHardwareRegisterWrite& write,
        std::string* error = nullptr) = 0;
    virtual bool SubmitDrawPacket(const Oot3dPicaDrawPacket& packet,
                                  std::string* error = nullptr) = 0;
    // The same draw from the frontend state itself; a sink that stores
    // packets may construct it in place (one copy less per draw).
    virtual bool SubmitDrawPacketSource(const Oot3dPicaDrawPacketSource& source,
                                        std::string* error = nullptr) {
        const Oot3dPicaDrawPacket packet(source);
        return SubmitDrawPacket(packet, error);
    }
    virtual bool SubmitInterruptAfterGpuWork(
        Oot3dPicaInterruptId interrupt, std::string* error = nullptr) {
        (void)interrupt;
        (void)error;
        return true;
    }
    virtual bool SubmitDisplayTransfer(
        const Oot3dPicaDisplayTransfer&, bool* deferredToGpu,
        std::string* error = nullptr,
        bool* cpuCopySuppressed = nullptr) {
        if (deferredToGpu != nullptr) {
            *deferredToGpu = false;
        }
        if (cpuCopySuppressed != nullptr) {
            *cpuCopySuppressed = false;
        }
        (void)error;
        return true;
    }
    virtual bool SubmitMemoryFill(
        const Oot3dPicaMemoryFillCommand&, bool* deferredToGpu,
        std::string* error = nullptr) {
        if (deferredToGpu != nullptr) {
            *deferredToGpu = false;
        }
        (void)error;
        return true;
    }
    // Optional scope around a single SubmitCommandList execution so a sink can
    // coalesce per-target bookkeeping across consecutive draws in one list.
    virtual void BeginCommandListBatch() {}
    virtual void EndCommandListBatch() {}
};

// Lê um command buffer da PICA pelo endereço FÍSICO (CMDBUF_ADDRn * 8) para
// CMDBUF_JUMP0/1: devolve as palavras e o endereço do guest onde o buffer
// está mapeado (atribuição das escritas). False = faixa sem mapa.
using Oot3dPicaCommandBufferReader = std::function<bool(
    uint32_t physicalAddress, uint32_t byteSize, std::vector<uint32_t>& words,
    uint32_t& guestAddress)>;

using Oot3dPicaCommandBufferViewReader = std::function<bool(
    uint32_t physicalAddress, uint32_t byteSize,
    std::span<const uint32_t>& words, uint32_t& guestAddress)>;

class Oot3dNativePicaFrontend {
  public:
    explicit Oot3dNativePicaFrontend(
        Oot3dPicaPacketSink* packetSink = nullptr);
    void SetPacketSink(Oot3dPicaPacketSink* packetSink);
    void SetDiagnosticHistoryEnabled(bool enabled);
    // config/offload_capture: without diagnostic history, draws reach the
    // sink as SubmitDrawPacketSource (built in place by the queue).
    void SetInPlaceDrawPackets(bool enabled) noexcept {
        mInPlaceDrawPackets = enabled;
    }
    void SetCommandBufferReader(Oot3dPicaCommandBufferReader reader) {
        mCommandBufferReader = std::move(reader);
    }
    void SetCommandBufferViewReader(Oot3dPicaCommandBufferViewReader reader) {
        mCommandBufferViewReader = std::move(reader);
    }
    void SetCommandListCompositionDomain(
        Oot3dPicaCompositionDomain domain) noexcept;
    bool SetNextCommandListCompositionSpans(
        uint32_t commandListAddress, uint32_t commandListSize,
        std::span<const Oot3dPicaCommandListCompositionSpan> spans,
        std::string* error = nullptr);

    bool WriteHardwareRegisters(uint32_t baseOffset,
                                std::span<const uint32_t> values,
                                std::string* error = nullptr);
    bool WriteHardwareRegistersWithMask(
        uint32_t baseOffset, std::span<const uint32_t> values,
        std::span<const uint32_t> masks, std::string* error = nullptr);
    bool SubmitGspCommand(const Oot3dGspCommandPacket& command,
                          std::span<const uint32_t> commandListWords = {},
                          std::string* error = nullptr,
                          bool* displayTransferDeferredToGpu = nullptr,
                          bool* memoryFillDeferredToGpu = nullptr,
                          bool* displayTransferCpuCopySuppressed = nullptr);
    std::optional<uint32_t> ReadHardwareRegister(uint32_t offset) const;
    size_t HardwareWriteCount() const;
    std::span<const Oot3dPicaHardwareRegisterWrite> PendingWrites() const;
    std::vector<Oot3dPicaHardwareRegisterWrite> TakePendingWrites();
    std::optional<uint32_t> ReadPicaRegister(uint16_t registerId) const;
    std::span<const Oot3dGspCommandPacket> PendingGspCommands() const;
    std::span<const Oot3dPicaRegisterWrite> PendingRegisterWrites() const;
    std::span<const Oot3dPicaDrawPacket> PendingDrawPackets() const;
    std::vector<Oot3dPicaInterruptId> TakePendingInterrupts();
    nlohmann::json CaptureState() const;
    bool RestoreState(const nlohmann::json& state,
                      std::string* error = nullptr);
    [[nodiscard]] uint64_t PagedRegisterCopyBytes() const noexcept {
        return mRegisterWriter.BytesCopied();
    }
    [[nodiscard]] uint64_t PagedVertexFloatCopyBytes() const noexcept {
        return mVertexFloatWriter.BytesCopied();
    }
    [[nodiscard]] uint64_t PagedGeometryFloatCopyBytes() const noexcept {
        return mGeometryFloatWriter.BytesCopied();
    }
    [[nodiscard]] uint64_t PagedStateCopyBytes() const noexcept {
        return PagedRegisterCopyBytes() + PagedVertexFloatCopyBytes() +
               PagedGeometryFloatCopyBytes();
    }
    void ResetPagedStateCopyBytes() noexcept {
        mRegisterWriter.ResetBytesCopied();
        mVertexFloatWriter.ResetBytesCopied();
        mGeometryFloatWriter.ResetBytesCopied();
    }

  private:
    struct PackedAttributeQueue {
        std::array<uint32_t, 4> Words{};
        size_t Count = 0;
    };

    void SetPicaRegister(size_t id, uint32_t value) noexcept {
        const uint32_t old = mPicaRegisters[id];
        mPicaRegisters[id] = value;
        mDirtyRegisterPagesMask |=
            static_cast<uint32_t>(value != old) << (id >> Oot3dPicaRegisterFile::PageShift);
    }
    void SetVertexFloatUniform(size_t index,
                               const std::array<float, 4>& value) noexcept {
        const auto oldBits =
            std::bit_cast<std::array<uint64_t, 2>>(mVertexFloatUniforms[index]);
        const auto newBits = std::bit_cast<std::array<uint64_t, 2>>(value);
        mVertexFloatUniforms[index] = value;
        const bool changed =
            ((oldBits[0] ^ newBits[0]) | (oldBits[1] ^ newBits[1])) != 0U;
        mDirtyVertexFloatPagesMask |=
            static_cast<uint32_t>(changed) << (index >> Oot3dPicaFloatUniformTable::PageShift);
    }
    void SetGeometryFloatUniform(size_t index,
                                 const std::array<float, 4>& value) noexcept {
        const auto oldBits =
            std::bit_cast<std::array<uint64_t, 2>>(mGeometryFloatUniforms[index]);
        const auto newBits = std::bit_cast<std::array<uint64_t, 2>>(value);
        mGeometryFloatUniforms[index] = value;
        const bool changed =
            ((oldBits[0] ^ newBits[0]) | (oldBits[1] ^ newBits[1])) != 0U;
        mDirtyGeometryFloatPagesMask |=
            static_cast<uint32_t>(changed) << (index >> Oot3dPicaFloatUniformTable::PageShift);
    }
    void MaterializeGeometryShaderIfMirrored();

    // Gives mLightingLuts its ContentHash: taken from a recently hashed
    // snapshot with the same tables when there is one (the full hash is a
    // byte-serial FNV-1a over 24 KiB, about 2.5% of the game thread).
    void HashLightingLuts();
    // A command's extra words when they all go to the vertex shader's float
    // uniform data registers (matrices: hundreds of words per draw): the
    // effects of applying each word on its own, in one loop. False (nothing
    // done) for any other command, or with diagnostic history on.
    bool ApplyVertexFloatUniformRun(uint16_t registerId, bool grouped,
                                    uint8_t parameterMask,
                                    std::span<const uint32_t> values);
    // A whole command that starts at a float uniform data register (first
    // word included), and the words themselves (`head`: no word or one).
    bool ApplyVertexFloatUniformCommand(uint16_t registerId, bool grouped,
                                        uint8_t parameterMask, uint32_t value,
                                        std::span<const uint32_t> extraWords);
    void WriteVertexFloatUniformWords(std::span<const uint32_t> head,
                                      std::span<const uint32_t> values);
    // The fixed-attribute index register with its three data words.
    bool ApplyDefaultAttributeCommand(uint16_t registerId, bool grouped,
                                      uint8_t parameterMask, uint32_t value,
                                      std::span<const uint32_t> extraWords);
    // The same for the vertex shader's program and operand-descriptor data
    // registers. SM3DL uploads a program about ten times per frame and goes
    // round a few programs: words that are already there are only compared,
    // and a change seen before takes the table it gave then (see
    // ApplyProgramTableWords).
    bool ApplyVertexProgramRun(uint16_t registerId, bool grouped,
                               uint8_t parameterMask,
                               std::span<const uint32_t> values);
    // A whole command whose first word and extra words all go to those data
    // registers: the effects of applying each word on its own. False
    // (nothing done) for any other command, or with diagnostic history on.
    bool ApplyVertexProgramCommand(uint16_t registerId, bool grouped,
                                   uint8_t parameterMask, uint32_t value,
                                   std::span<const uint32_t> extraWords);
    // `head` (no word or one) then `extras` into the program table (or the
    // operand-descriptor table) at the offset register's position, which
    // advances; the geometry shader's table too when it mirrors.
    void ApplyProgramTableWords(bool program, std::span<const uint32_t> head,
                                std::span<const uint32_t> extras);
    using ProgramTable = Oot3dPicaSharedArray<uint32_t, 4096>;
    void ApplyProgramTableRun(ProgramTable& table, size_t index,
                              std::span<const uint32_t> head,
                              std::span<const uint32_t> extras);
    // The same for the lighting lookup-table data registers (tables are
    // re-sent per material: about 175 words per SM3DL draw).
    bool ApplyLightingLutRun(uint16_t registerId, bool grouped,
                             uint8_t parameterMask,
                             std::span<const uint32_t> values);
    bool ApplyLightingLutCommand(uint16_t registerId, bool grouped,
                                 uint8_t parameterMask, uint32_t value,
                                 std::span<const uint32_t> extraWords);
    // One word into the lighting tables at the config register's position
    // (and the position advances), as the hardware does.
    void WriteLightingLutWord(uint32_t writeValue);
    void WriteLightingLutWords(std::span<const uint32_t> head,
                               std::span<const uint32_t> values);
    void ApplyLightingLutWordsNow(size_t table, size_t index,
                                  std::span<const uint32_t> values);
    void FlushPendingLightingLutRuns();
    [[nodiscard]] std::array<uint32_t, Oot3dPicaLightingLutState::PackedEntryCount>
    LightingLutEntriesWithPending() const;
    void ApplyShaderRegisterSideEffects(uint16_t registerId,
                                        uint32_t writeValue);
    void ApplyShaderStageRegisterSideEffects(
        uint16_t registerId, uint32_t writeValue, uint16_t stageBase,
        Oot3dPicaShaderState& shader, PackedAttributeQueue& uniformQueue,
        bool mirrorToGeometryShader);

    Oot3dPicaPacketSink* mPacketSink = nullptr;
    Oot3dPicaCommandBufferReader mCommandBufferReader;
    Oot3dPicaCommandBufferViewReader mCommandBufferViewReader;
    std::unordered_map<uint32_t, uint32_t> mHardwareRegisters;
    std::vector<Oot3dPicaHardwareRegisterWrite> mPendingWrites;
    std::array<uint32_t, 0x300> mPicaRegisters{};
    Oot3dPicaRegisterFile::Writer mRegisterWriter;
    Oot3dPicaRegisterFile mPagedRegisters;
    uint32_t mDirtyRegisterPagesMask = 0xFFFFFFU;
    std::vector<Oot3dGspCommandPacket> mPendingGspCommands;
    std::vector<Oot3dPicaRegisterWrite> mPendingRegisterWrites;
    std::vector<Oot3dPicaDrawPacket> mPendingDrawPackets;
    std::vector<Oot3dPicaInterruptId> mPendingInterrupts;
    // Command lists reached through CMDBUF_JUMP (SubmitGspCommand).
    std::array<std::vector<uint32_t>, 2> mJumpListWords;
    uint32_t mJumpListNext = 0;
    Oot3dPicaShaderState mVertexShader;
    Oot3dPicaShaderState mGeometryShader;
    std::array<std::array<float, 4>, 96> mVertexFloatUniforms{};
    Oot3dPicaFloatUniformTable::Writer mVertexFloatWriter;
    uint32_t mDirtyVertexFloatPagesMask = 0U;
    std::array<std::array<float, 4>, 96> mGeometryFloatUniforms{};
    Oot3dPicaFloatUniformTable::Writer mGeometryFloatWriter;
    uint32_t mDirtyGeometryFloatPagesMask = 0U;
    // True while mGeometryShader is logically identical to mVertexShader
    // (100% of draws when the geometry shader is not configured separately).
    bool mGeometryShaderMirrored = true;
    Oot3dPicaFogLutState mFogLut;
    Oot3dPicaProcTexLutState mProcTexLuts;
    std::shared_ptr<Oot3dPicaLightingLutState> mLightingLuts =
        std::make_shared<Oot3dPicaLightingLutState>();
    // Snapshots hashed recently, immutable while held here (a write to the
    // tables copies a snapshot that anything else holds).
    struct LightingLutHashMemo {
        uint64_t Prefilter = 0;
        std::shared_ptr<const Oot3dPicaLightingLutState> State;
    };
    std::array<LightingLutHashMemo, 16> mLightingLutHashMemo{};
    size_t mLightingLutHashMemoNext = 0;
    // Uploads kept instead of applied while *mLightingLuts is a snapshot of
    // known hash (mLightingLutsCanonical): table, start position and word
    // count of each, and their words in order.
    struct LightingLutRun {
        uint32_t Table = 0;
        uint32_t Index = 0;
        uint32_t Count = 0;
        bool operator==(const LightingLutRun&) const = default;
    };
    std::vector<LightingLutRun> mPendingLutRuns;
    std::vector<uint32_t> mPendingLutWords;
    uint32_t mPendingLutTablesMask = 0U;
    std::vector<LightingLutRun> mFlushingLutRuns;
    std::vector<uint32_t> mFlushingLutWords;
    bool mLightingLutsCanonical = false;
    // From a snapshot, a sequence of uploads, to the snapshot it gives.
    struct LightingLutTransition {
        std::shared_ptr<const Oot3dPicaLightingLutState> From;
        uint64_t Key = 0;
        std::vector<LightingLutRun> Runs;
        std::vector<uint32_t> Words;
        std::shared_ptr<Oot3dPicaLightingLutState> To;
        std::array<uint64_t, 4> ToLanes{};
    };
    std::array<LightingLutTransition, 48> mLutTransitions{};
    size_t mLutTransitionNext = 0;
    // Program and operand-descriptor tables seen (one table per content, so
    // a content has one mutation identity while it is kept here), and from
    // a table (by its mutation identity) and the words written at an
    // offset, the table that gave. A table kept here is shared, so a later
    // write goes to a copy and the kept one stays as it is.
    struct ProgramTableContent {
        uint64_t Hash = 0;
        ProgramTable Table;
    };
    struct ProgramTableTransition {
        uint64_t From = 0;
        size_t Index = 0;
        std::vector<uint32_t> Words;
        ProgramTable To;
    };
    static constexpr size_t kMaximumProgramTableContents = 64U;
    static constexpr size_t kMaximumProgramTableTransitions = 192U;
    std::vector<ProgramTableContent> mProgramTableContents;
    size_t mProgramTableContentNext = 0;
    std::vector<ProgramTableTransition> mProgramTableTransitions;
    size_t mProgramTableTransitionNext = 0;
    uint64_t mProgramTableTransitionHits = 0;
    uint64_t mProgramTableTransitionMisses = 0;
    uint64_t mLutTransitionHits = 0;
    uint64_t mLutTransitionMisses = 0;
    // The quick hash's lanes for *mLightingLuts, updated on each write.
    std::array<uint64_t, 4> mLightingLutPrefilterLanes{};
    bool mLightingLutPrefilterValid = false;
    uint64_t mLightingLutHashLookups = 0;
    uint64_t mLightingLutHashHits = 0;
    std::array<std::array<float, 4>, 16> mDefaultAttributes{};
    PackedAttributeQueue mVertexUniformQueue;
    PackedAttributeQueue mGeometryUniformQueue;
    PackedAttributeQueue mDefaultAttributeQueue;
    size_t mHardwareWriteCount = 0;
    bool mDiagnosticHistoryEnabled = true;
    bool mInPlaceDrawPackets = false;
    Oot3dPicaCompositionDomain mCommandListCompositionDomain =
        Oot3dPicaCompositionDomain::Unknown;
    uint32_t mCompositionSpanCommandListAddress = 0;
    uint32_t mCompositionSpanCommandListSize = 0;
    std::vector<Oot3dPicaCommandListCompositionSpan>
        mNextCommandListCompositionSpans;
};

} // namespace Oot3dNativeGame

template <typename Value, size_t Size, size_t PageSize>
struct std::tuple_size<
    Oot3dNativeGame::Oot3dPicaPagedArray<Value, Size, PageSize>>
    : std::integral_constant<size_t, Size> {};
