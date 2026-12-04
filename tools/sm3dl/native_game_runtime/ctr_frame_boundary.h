#pragma once

// Game frame boundary provider: detects completed frames via GSP framebuffer
// commits presented on the next VBlank (both nngx shared-memory dirty flags
// and direct gsp::Gpu SetBufferSwap IPC).

#include "ctr_title_profile.h"

#include <array>
#include <cstdint>
#include <memory>
#include <span>

namespace Sm3dlNativeGame {

enum class FrameBoundaryCommitKind : uint8_t {
    // gsp::Gpu SetBufferSwap (IPC).
    SetBufferSwap,
    // Framebuffer info marked dirty in GSP shared memory, consumed on PDC.
    SharedMemoryInfo,
};

constexpr const char* FrameBoundarySourceName(
    CtrFrameBoundarySource source) noexcept {
    switch (source) {
    case CtrFrameBoundarySource::GspPresent:
        return "gsp_present";
    }
    return "unknown";
}

struct FrameBoundaryStats {
    uint64_t Boundaries = 0;
    uint64_t VBlanks = 0;
    std::array<uint64_t, 2> ScreenCommits{};
    uint64_t SetBufferSwapCommits = 0;
    uint64_t SharedMemoryCommits = 0;
    uint64_t FirstBoundaryVBlank = 0;
    uint64_t LastBoundaryVBlank = 0;
    uint64_t MinimumIntervalVBlanks = 0;
    uint64_t MaximumIntervalVBlanks = 0;
    std::array<uint64_t, 5> IntervalHistogram{};

    [[nodiscard]] double BoundariesPerVBlank() const noexcept {
        if (Boundaries < 2U || LastBoundaryVBlank <= FirstBoundaryVBlank) {
            return 0.0;
        }
        return static_cast<double>(Boundaries - 1U) /
               static_cast<double>(LastBoundaryVBlank - FirstBoundaryVBlank);
    }
};

class FrameBoundaryProvider {
  public:
    virtual ~FrameBoundaryProvider() = default;

    [[nodiscard]] virtual CtrFrameBoundarySource Source() const noexcept = 0;
    [[nodiscard]] virtual std::span<const uint32_t>
    GuestHookPcs() const noexcept = 0;
    virtual bool ObserveGuestBlock(uint32_t pc) noexcept = 0;
    virtual void ObserveFramebufferCommit(uint32_t screen,
                                          FrameBoundaryCommitKind kind) noexcept {
        if (screen < mStats.ScreenCommits.size()) {
            ++mStats.ScreenCommits[screen];
        }
        if (kind == FrameBoundaryCommitKind::SetBufferSwap) {
            ++mStats.SetBufferSwapCommits;
        } else {
            ++mStats.SharedMemoryCommits;
        }
    }
    virtual bool ObserveVBlank() noexcept {
        ++mStats.VBlanks;
        return false;
    }

    [[nodiscard]] const FrameBoundaryStats& Stats() const noexcept {
        return mStats;
    }

  protected:
    void RecordBoundary() noexcept {
        ++mStats.Boundaries;
        const uint64_t vblank = mStats.VBlanks;
        if (mStats.Boundaries == 1U) {
            mStats.FirstBoundaryVBlank = vblank;
        } else if (vblank > mStats.LastBoundaryVBlank) {
            const uint64_t interval = vblank - mStats.LastBoundaryVBlank;
            if (mStats.MinimumIntervalVBlanks == 0U ||
                interval < mStats.MinimumIntervalVBlanks) {
                mStats.MinimumIntervalVBlanks = interval;
            }
            if (interval > mStats.MaximumIntervalVBlanks) {
                mStats.MaximumIntervalVBlanks = interval;
            }
            const uint64_t bucket =
                interval >= mStats.IntervalHistogram.size()
                    ? mStats.IntervalHistogram.size() - 1U
                    : interval - 1U;
            ++mStats.IntervalHistogram[bucket];
        }
        mStats.LastBoundaryVBlank = vblank;
    }

    FrameBoundaryStats mStats;
};

// Framebuffer commit presented on the next VBlank.
class GspPresentFrameBoundaryProvider final : public FrameBoundaryProvider {
  public:
    [[nodiscard]] CtrFrameBoundarySource Source() const noexcept override {
        return CtrFrameBoundarySource::GspPresent;
    }
    [[nodiscard]] std::span<const uint32_t>
    GuestHookPcs() const noexcept override {
        return {};
    }
    bool ObserveGuestBlock(uint32_t) noexcept override { return false; }
    void ObserveFramebufferCommit(uint32_t screen,
                                  FrameBoundaryCommitKind kind) noexcept override {
        FrameBoundaryProvider::ObserveFramebufferCommit(screen, kind);
        mCommitPending = true;
    }
    bool ObserveVBlank() noexcept override {
        FrameBoundaryProvider::ObserveVBlank();
        if (!mCommitPending) {
            return false;
        }
        mCommitPending = false;
        RecordBoundary();
        return true;
    }

  private:
    bool mCommitPending = false;
};

inline std::unique_ptr<FrameBoundaryProvider>
MakeFrameBoundaryProvider(CtrFrameBoundarySource) {
    return std::make_unique<GspPresentFrameBoundaryProvider>();
}

inline std::unique_ptr<FrameBoundaryProvider>
MakeFrameBoundaryProvider(const CtrTitleProfile& profile) {
    return MakeFrameBoundaryProvider(profile.FrameBoundary);
}

} // namespace Sm3dlNativeGame
