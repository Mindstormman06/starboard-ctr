#pragma once

#include "recomp/a32_runtime.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace Sm3dlNativeGame {

enum class Sm3dlAotFlagMask : uint8_t {
    None = 0,
    V = 1U << 0U,
    C = 1U << 1U,
    Z = 1U << 2U,
    N = 1U << 3U,
    Nz = (1U << 3U) | (1U << 2U),
    Nzc = (1U << 3U) | (1U << 2U) | (1U << 1U),
    Nzcv = (1U << 3U) | (1U << 2U) | (1U << 1U) | (1U << 0U),
};

constexpr Sm3dlAotFlagMask operator|(
    Sm3dlAotFlagMask left, Sm3dlAotFlagMask right) noexcept {
    return static_cast<Sm3dlAotFlagMask>(
        static_cast<uint8_t>(left) | static_cast<uint8_t>(right));
}

constexpr bool Sm3dlAotFlagLive(
    Sm3dlAotFlagMask mask, Sm3dlAotFlagMask flag) noexcept {
    return (static_cast<uint8_t>(mask) & static_cast<uint8_t>(flag)) != 0U;
}

class Sm3dlAotLazyFlags {
  public:
    explicit Sm3dlAotLazyFlags(uint32_t cpsr) noexcept {
        AssignPackedNzcv(cpsr);
    }

    [[nodiscard]] bool N() const noexcept { return mN; }
    [[nodiscard]] bool Z() const noexcept { return mZ; }
    [[nodiscard]] bool C() const noexcept { return mC; }
    [[nodiscard]] bool V() const noexcept { return mV; }

    void AssignPackedNzcv(uint32_t cpsr) noexcept {
        using namespace sm3dl::recomp::a32;
        mN = (cpsr & kFlagN) != 0U;
        mZ = (cpsr & kFlagZ) != 0U;
        mC = (cpsr & kFlagC) != 0U;
        mV = (cpsr & kFlagV) != 0U;
    }

    [[nodiscard]] uint32_t Materialize(uint32_t preservedCpsr) const noexcept {
        using namespace sm3dl::recomp::a32;
        return (preservedCpsr & ~(kFlagN | kFlagZ | kFlagC | kFlagV)) |
               (mN ? kFlagN : 0U) | (mZ ? kFlagZ : 0U) |
               (mC ? kFlagC : 0U) | (mV ? kFlagV : 0U);
    }

    void SetNz(uint32_t value, Sm3dlAotFlagMask live) noexcept {
        if (Sm3dlAotFlagLive(live, Sm3dlAotFlagMask::N)) {
            mN = (value & 0x80000000U) != 0U;
        }
        if (Sm3dlAotFlagLive(live, Sm3dlAotFlagMask::Z)) {
            mZ = value == 0U;
        }
    }

    void SetNz64(uint64_t value, Sm3dlAotFlagMask live) noexcept {
        if (Sm3dlAotFlagLive(live, Sm3dlAotFlagMask::N)) {
            mN = (value & UINT64_C(0x8000000000000000)) != 0U;
        }
        if (Sm3dlAotFlagLive(live, Sm3dlAotFlagMask::Z)) {
            mZ = value == 0U;
        }
    }

    void SetLogical(
        uint32_t value, bool carry, Sm3dlAotFlagMask live) noexcept {
        SetNz(value, live);
        if (Sm3dlAotFlagLive(live, Sm3dlAotFlagMask::C)) {
            mC = carry;
        }
    }

    void SetAdd(
        uint32_t left, uint32_t right, Sm3dlAotFlagMask live) noexcept {
        const uint32_t value = left + right;
        SetNz(value, live);
        if (Sm3dlAotFlagLive(live, Sm3dlAotFlagMask::C)) {
            mC = static_cast<uint64_t>(left) + right > UINT64_C(0xFFFFFFFF);
        }
        if (Sm3dlAotFlagLive(live, Sm3dlAotFlagMask::V)) {
            mV = ((~(left ^ right) & (left ^ value)) & 0x80000000U) != 0U;
        }
    }

    void SetSubtract(
        uint32_t left, uint32_t right, Sm3dlAotFlagMask live) noexcept {
        const uint32_t value = left - right;
        SetNz(value, live);
        if (Sm3dlAotFlagLive(live, Sm3dlAotFlagMask::C)) {
            mC = left >= right;
        }
        if (Sm3dlAotFlagLive(live, Sm3dlAotFlagMask::V)) {
            mV = (((left ^ right) & (left ^ value)) & 0x80000000U) != 0U;
        }
    }

    [[nodiscard]] uint32_t AddWithCarry(
        uint32_t left, uint32_t right, bool carryIn,
        Sm3dlAotFlagMask live) noexcept {
        const uint64_t wide = static_cast<uint64_t>(left) + right +
                              (carryIn ? UINT64_C(1) : UINT64_C(0));
        const uint32_t value = static_cast<uint32_t>(wide);
        SetNz(value, live);
        if (Sm3dlAotFlagLive(live, Sm3dlAotFlagMask::C)) {
            mC = wide > UINT64_C(0xFFFFFFFF);
        }
        if (Sm3dlAotFlagLive(live, Sm3dlAotFlagMask::V)) {
            mV = ((~(left ^ right) & (left ^ value)) & 0x80000000U) != 0U;
        }
        return value;
    }

  private:
    bool mN = false;
    bool mZ = false;
    bool mC = false;
    bool mV = false;
};


class Sm3dlAotArchitecturalState {
  public:
    explicit Sm3dlAotArchitecturalState(
        sm3dl::recomp::a32::GuestState& guest) noexcept
        : mGuest(guest), Flags(guest.cpsr), mPreservedCpsr(guest.cpsr) {
        for (size_t index = 0; index < R.size(); ++index) {
            R[index] = guest.r[index];
        }
    }

    void Flush(uint16_t gprMask, bool flushFlags) noexcept {
        for (size_t index = 0; index < R.size(); ++index) {
            if ((gprMask & (1U << index)) != 0U) {
                mGuest.r[index] = R[index];
            }
        }
        if (flushFlags) {
            mGuest.cpsr = Flags.Materialize(mPreservedCpsr);
        }
    }

    void Reload(uint16_t gprMask, bool reloadFlags) noexcept {
        for (size_t index = 0; index < R.size(); ++index) {
            if ((gprMask & (1U << index)) != 0U) {
                R[index] = mGuest.r[index];
            }
        }
        if (reloadFlags) {
            mPreservedCpsr = mGuest.cpsr;
            Flags.AssignPackedNzcv(mGuest.cpsr);
        }
    }

    void SetPreservedCpsrBits(uint32_t mask, uint32_t value) noexcept {
        mPreservedCpsr = (mPreservedCpsr & ~mask) | (value & mask);
    }

    void SetSaturationFlag(bool saturated) noexcept {
        if (saturated) {
            mPreservedCpsr |= 1U << 27U;
        }
    }

    [[nodiscard]] uint32_t MaterializeCpsr() const noexcept {
        return Flags.Materialize(mPreservedCpsr);
    }

    [[nodiscard]] uint32_t PreservedCpsr() const noexcept {
        return mPreservedCpsr;
    }

    std::array<uint32_t, 15> R{};
    Sm3dlAotLazyFlags Flags;

  private:
    sm3dl::recomp::a32::GuestState& mGuest;
    uint32_t mPreservedCpsr = 0U;
};

inline void Sm3dlAotSetNz(
    Sm3dlAotArchitecturalState& state, uint32_t value,
    Sm3dlAotFlagMask live = Sm3dlAotFlagMask::Nz) noexcept {
    state.Flags.SetNz(value, live);
}

inline void Sm3dlAotSetNz(
    Sm3dlAotLazyFlags& flags, uint32_t value,
    Sm3dlAotFlagMask live = Sm3dlAotFlagMask::Nz) noexcept {
    flags.SetNz(value, live);
}

inline void Sm3dlAotSetNz64(
    Sm3dlAotArchitecturalState& state, uint64_t value,
    Sm3dlAotFlagMask live = Sm3dlAotFlagMask::Nz) noexcept {
    state.Flags.SetNz64(value, live);
}

inline void Sm3dlAotSetNz64(
    Sm3dlAotLazyFlags& flags, uint64_t value,
    Sm3dlAotFlagMask live = Sm3dlAotFlagMask::Nz) noexcept {
    flags.SetNz64(value, live);
}

inline void Sm3dlAotSetLogicalFlags(
    Sm3dlAotArchitecturalState& state, uint32_t value, bool carry,
    Sm3dlAotFlagMask live = Sm3dlAotFlagMask::Nzc) noexcept {
    state.Flags.SetLogical(value, carry, live);
}

inline void Sm3dlAotSetLogicalFlags(
    Sm3dlAotLazyFlags& flags, uint32_t value, bool carry,
    Sm3dlAotFlagMask live = Sm3dlAotFlagMask::Nzc) noexcept {
    flags.SetLogical(value, carry, live);
}

inline void Sm3dlAotSetSubtractFlags(
    Sm3dlAotArchitecturalState& state,
    uint32_t left, uint32_t right,
    Sm3dlAotFlagMask live = Sm3dlAotFlagMask::Nzcv) noexcept {
    state.Flags.SetSubtract(left, right, live);
}

inline void Sm3dlAotSetSubtractFlags(
    Sm3dlAotLazyFlags& flags, uint32_t left, uint32_t right,
    Sm3dlAotFlagMask live = Sm3dlAotFlagMask::Nzcv) noexcept {
    flags.SetSubtract(left, right, live);
}

inline void Sm3dlAotSetAddFlags(
    Sm3dlAotArchitecturalState& state,
    uint32_t left, uint32_t right,
    Sm3dlAotFlagMask live = Sm3dlAotFlagMask::Nzcv) noexcept {
    state.Flags.SetAdd(left, right, live);
}

inline void Sm3dlAotSetAddFlags(
    Sm3dlAotLazyFlags& flags, uint32_t left, uint32_t right,
    Sm3dlAotFlagMask live = Sm3dlAotFlagMask::Nzcv) noexcept {
    flags.SetAdd(left, right, live);
}

inline uint32_t Sm3dlAotAddWithCarry(
    Sm3dlAotArchitecturalState& state,
    uint32_t left, uint32_t right, bool carryIn, bool setFlags,
    Sm3dlAotFlagMask live = Sm3dlAotFlagMask::Nzcv) noexcept {
    return state.Flags.AddWithCarry(
        left, right, carryIn,
        setFlags ? live : Sm3dlAotFlagMask::None);
}

inline uint32_t Sm3dlAotAddWithCarry(
    Sm3dlAotLazyFlags& flags,
    uint32_t left, uint32_t right, bool carryIn, bool setFlags,
    Sm3dlAotFlagMask live = Sm3dlAotFlagMask::Nzcv) noexcept {
    return flags.AddWithCarry(
        left, right, carryIn,
        setFlags ? live : Sm3dlAotFlagMask::None);
}

inline void Sm3dlAotSetSaturationFlag(
    Sm3dlAotArchitecturalState& state, bool saturated) noexcept {
    state.SetSaturationFlag(saturated);
}

} // namespace Sm3dlNativeGame
