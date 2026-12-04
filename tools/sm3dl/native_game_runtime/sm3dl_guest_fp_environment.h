#pragma once

// Host floating-point environment for native AArch64 VFP execution
// (whole_aot_cpp.py --native-vfp-aarch64).
//
// ARMv8 uses one pseudocode for AArch32 VFP and AArch64 scalar FP: the
// FPSCR control bits RMode (23:22), FZ (24) and DN (25) live at the same
// positions in FPCR, and the cumulative flags IOC, DZC, OFC, UFC, IXC (4:0)
// and IDC (7) at the same positions in FPSR. Generated code therefore runs
// with the guest's FPSCR mode in FPCR and lets the hardware accumulate the
// guest's flags in FPSR, as Dynarmic's arm64 backend does:
//
// - Sm3dlGuestFpScope (entry of ExecuteSm3dlWholeAotFunction) saves the host
//   FPCR/FPSR, loads FPCR from the guest FPSCR and clears FPSR. On exit it
//   ORs FPSR into the guest FPSCR and restores the host registers.
// - Sm3dlGuestFpHostCallScope (external calls and block-entry callbacks)
//   folds FPSR into the guest FPSCR and runs the callee under the host FPCR;
//   afterwards it reloads FPCR from the (possibly changed) guest FPSCR.
// - Sm3dlGuestFpSlowPathScope (memory slow paths) runs host code under the
//   host FPCR and restores the guest FPCR and FPSR untouched afterwards.
//
// All scopes are no-ops unless a guest scope is active on this thread, and
// compile to nothing on hosts other than AArch64. Code that never enables the
// native VFP mode pays one thread-local load per external call.

#include <cstdint>

#if defined(__aarch64__) && (defined(__GNUC__) || defined(__clang__))
#define SM3DL_GUEST_FP_AARCH64 1
#else
#define SM3DL_GUEST_FP_AARCH64 0
#endif

namespace Sm3dlNativeGame {

inline constexpr std::uint32_t kSm3dlGuestFpControlMask = 0x03C00000U;  // DN|FZ|RMode
inline constexpr std::uint32_t kSm3dlGuestFpFlagMask = 0x0000009FU;     // IDC|IXC..IOC

#if SM3DL_GUEST_FP_AARCH64

[[nodiscard]] inline std::uint64_t Sm3dladFpcr() noexcept {
    std::uint64_t value;
    asm volatile("mrs %0, fpcr" : "=r"(value));
    return value;
}

inline void Sm3dlWriteFpcr(std::uint64_t value) noexcept {
    asm volatile("msr fpcr, %0" : : "r"(value));
}

[[nodiscard]] inline std::uint64_t Sm3dladFpsr() noexcept {
    std::uint64_t value;
    asm volatile("mrs %0, fpsr" : "=r"(value));
    return value;
}

inline void Sm3dlWriteFpsr(std::uint64_t value) noexcept {
    asm volatile("msr fpsr, %0" : : "r"(value));
}

[[nodiscard]] constexpr std::uint64_t Sm3dlGuestFpcr(
    std::uint64_t hostFpcr, std::uint32_t fpscr) noexcept {
    return (hostFpcr & ~std::uint64_t{kSm3dlGuestFpControlMask}) |
           (fpscr & kSm3dlGuestFpControlMask);
}

struct Sm3dlGuestFpThreadState final {
    bool Active = false;
    std::uint64_t HostFpcr = 0;
};

inline thread_local Sm3dlGuestFpThreadState gSm3dlGuestFp{};

// FPSR -> guest FPSCR cumulative flags (VMRS and every observable exit).
inline void Sm3dlGuestFpFoldFlags(std::uint32_t& fpscr) noexcept {
    fpscr |= static_cast<std::uint32_t>(Sm3dladFpsr()) & kSm3dlGuestFpFlagMask;
}

// VMSR: the new FPSCR replaces mode and cumulative flags.
inline void Sm3dlGuestFpLoadControl(std::uint32_t fpscr) noexcept {
    Sm3dlWriteFpcr(Sm3dlGuestFpcr(gSm3dlGuestFp.HostFpcr, fpscr));
    Sm3dlWriteFpsr(0U);
}

class Sm3dlGuestFpScope final {
public:
    explicit Sm3dlGuestFpScope(std::uint32_t& fpscr) noexcept
        : mFpscr(fpscr),
          mPrevious(gSm3dlGuestFp),
          mHostFpcr(Sm3dladFpcr()),
          mHostFpsr(Sm3dladFpsr()) {
        gSm3dlGuestFp = {true, mHostFpcr};
        const std::uint64_t guest = Sm3dlGuestFpcr(mHostFpcr, fpscr);
        if (guest != mHostFpcr) {
            Sm3dlWriteFpcr(guest);
        }
        Sm3dlWriteFpsr(0U);
    }

    Sm3dlGuestFpScope(const Sm3dlGuestFpScope&) = delete;
    Sm3dlGuestFpScope& operator=(const Sm3dlGuestFpScope&) = delete;

    ~Sm3dlGuestFpScope() noexcept {
        Sm3dlGuestFpFoldFlags(mFpscr);
        if (Sm3dladFpcr() != mHostFpcr) {
            Sm3dlWriteFpcr(mHostFpcr);
        }
        Sm3dlWriteFpsr(mHostFpsr);
        gSm3dlGuestFp = mPrevious;
    }

private:
    std::uint32_t& mFpscr;
    Sm3dlGuestFpThreadState mPrevious;
    std::uint64_t mHostFpcr;
    std::uint64_t mHostFpsr;
};

class Sm3dlGuestFpHostCallScope final {
public:
    explicit Sm3dlGuestFpHostCallScope(std::uint32_t& fpscr) noexcept
        : mFpscr(fpscr), mActive(gSm3dlGuestFp.Active) {
        if (mActive) [[unlikely]] {
            Sm3dlGuestFpFoldFlags(fpscr);
            Sm3dlWriteFpcr(gSm3dlGuestFp.HostFpcr);
            Sm3dlWriteFpsr(0U);
            gSm3dlGuestFp.Active = false;
        }
    }

    Sm3dlGuestFpHostCallScope(const Sm3dlGuestFpHostCallScope&) = delete;
    Sm3dlGuestFpHostCallScope& operator=(const Sm3dlGuestFpHostCallScope&) = delete;

    ~Sm3dlGuestFpHostCallScope() noexcept {
        if (mActive) [[unlikely]] {
            gSm3dlGuestFp.Active = true;
            Sm3dlGuestFpLoadControl(mFpscr);
        }
    }

private:
    std::uint32_t& mFpscr;
    bool mActive;
};

class Sm3dlGuestFpSlowPathScope final {
public:
    Sm3dlGuestFpSlowPathScope() noexcept : mActive(gSm3dlGuestFp.Active) {
        if (mActive) [[unlikely]] {
            mGuestFpcr = Sm3dladFpcr();
            mGuestFpsr = Sm3dladFpsr();
            Sm3dlWriteFpcr(gSm3dlGuestFp.HostFpcr);
            gSm3dlGuestFp.Active = false;
        }
    }

    Sm3dlGuestFpSlowPathScope(const Sm3dlGuestFpSlowPathScope&) = delete;
    Sm3dlGuestFpSlowPathScope& operator=(const Sm3dlGuestFpSlowPathScope&) = delete;

    ~Sm3dlGuestFpSlowPathScope() noexcept {
        if (mActive) [[unlikely]] {
            gSm3dlGuestFp.Active = true;
            Sm3dlWriteFpcr(mGuestFpcr);
            Sm3dlWriteFpsr(mGuestFpsr);
        }
    }

private:
    bool mActive;
    std::uint64_t mGuestFpcr = 0;
    std::uint64_t mGuestFpsr = 0;
};

#else

inline void Sm3dlGuestFpFoldFlags(std::uint32_t&) noexcept {
}

inline void Sm3dlGuestFpLoadControl(std::uint32_t) noexcept {
}

class Sm3dlGuestFpScope final {
public:
    explicit Sm3dlGuestFpScope(std::uint32_t&) noexcept {
    }
};

class Sm3dlGuestFpHostCallScope final {
public:
    explicit Sm3dlGuestFpHostCallScope(std::uint32_t&) noexcept {
    }
};

class Sm3dlGuestFpSlowPathScope final {
public:
    Sm3dlGuestFpSlowPathScope() noexcept {
    }
};

#endif

} // namespace Sm3dlNativeGame
