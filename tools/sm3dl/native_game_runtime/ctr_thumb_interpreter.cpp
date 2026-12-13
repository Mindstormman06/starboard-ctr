#include "ctr_thumb_interpreter.h"

// ARMv6 Thumb semantics (ARM Architecture Reference Manual, ARMv6 edition):
// every data-processing instruction with only low registers sets the flags
// (there is no IT block before Thumb-2); the high-register ADD, MOV and the
// SP/PC-relative forms do not. Reading the PC gives the instruction's address
// plus 4. Checked against qemu-arm -cpu arm11mpcore by
// ctr_thumb_interpreter_tests.cpp and its vectors.

namespace Sm3dlNativeGame {
namespace {

using sm3dl::recomp::a32::GuestState;
using sm3dl::recomp::a32::MemoryBus;
using sm3dl::recomp::a32::kFlagC;
using sm3dl::recomp::a32::kFlagN;
using sm3dl::recomp::a32::kFlagV;
using sm3dl::recomp::a32::kFlagZ;

constexpr uint32_t kThumbBit = 0x20U;
constexpr uint32_t kLr = 14U;
constexpr uint32_t kSp = 13U;
constexpr uint32_t kPc = 15U;

void SetNz(GuestState& state, uint32_t result) noexcept {
    state.cpsr = (state.cpsr & ~(kFlagN | kFlagZ)) | (result & 0x80000000U) | (result == 0U ? kFlagZ : 0U);
}

void SetC(GuestState& state, bool carry) noexcept {
    state.cpsr = carry ? (state.cpsr | kFlagC) : (state.cpsr & ~kFlagC);
}

void SetV(GuestState& state, bool overflow) noexcept {
    state.cpsr = overflow ? (state.cpsr | kFlagV) : (state.cpsr & ~kFlagV);
}

bool Carry(const GuestState& state) noexcept { return (state.cpsr & kFlagC) != 0U; }

// a + b + carry with the ARM flags.
uint32_t AddWithCarry(GuestState& state, uint32_t a, uint32_t b, bool carryIn, bool setFlags) noexcept {
    const uint64_t unsignedSum = uint64_t{a} + uint64_t{b} + (carryIn ? 1U : 0U);
    const uint32_t result = static_cast<uint32_t>(unsignedSum);
    if (setFlags) {
        SetNz(state, result);
        SetC(state, (unsignedSum >> 32U) != 0U);
        SetV(state, ((~(a ^ b) & (a ^ result)) & 0x80000000U) != 0U);
    }
    return result;
}

bool ConditionPassed(uint32_t cond, uint32_t cpsr) noexcept {
    const bool n = (cpsr & kFlagN) != 0U;
    const bool z = (cpsr & kFlagZ) != 0U;
    const bool c = (cpsr & kFlagC) != 0U;
    const bool v = (cpsr & kFlagV) != 0U;
    switch (cond) {
    case 0x0: return z;
    case 0x1: return !z;
    case 0x2: return c;
    case 0x3: return !c;
    case 0x4: return n;
    case 0x5: return !n;
    case 0x6: return v;
    case 0x7: return !v;
    case 0x8: return c && !z;
    case 0x9: return !c || z;
    case 0xA: return n == v;
    case 0xB: return n != v;
    case 0xC: return !z && n == v;
    case 0xD: return z || n != v;
    default: return true;
    }
}

// Register-specified shifts (amount = Rs[7:0]) with the carry they produce.
uint32_t ShiftByRegister(GuestState& state, uint32_t kind, uint32_t value, uint32_t amount) noexcept {
    amount &= 0xFFU;
    if (amount == 0U) {
        return value; // C unchanged
    }
    switch (kind) {
    case 0: // LSL
        if (amount < 32U) {
            SetC(state, ((value >> (32U - amount)) & 1U) != 0U);
            return value << amount;
        }
        SetC(state, amount == 32U && (value & 1U) != 0U);
        return 0U;
    case 1: // LSR
        if (amount < 32U) {
            SetC(state, ((value >> (amount - 1U)) & 1U) != 0U);
            return value >> amount;
        }
        SetC(state, amount == 32U && (value & 0x80000000U) != 0U);
        return 0U;
    case 2: // ASR
        if (amount < 32U) {
            SetC(state, ((static_cast<int32_t>(value) >> (amount - 1U)) & 1) != 0);
            return static_cast<uint32_t>(static_cast<int32_t>(value) >> amount);
        }
        SetC(state, (value & 0x80000000U) != 0U);
        return (value & 0x80000000U) != 0U ? 0xFFFFFFFFU : 0U;
    default: { // ROR
        const uint32_t rotate = amount & 31U;
        const uint32_t result = rotate == 0U ? value : ((value >> rotate) | (value << (32U - rotate)));
        SetC(state, (result & 0x80000000U) != 0U);
        return result;
    }
    }
}

class Interpreter {
  public:
    Interpreter(GuestState& state, MemoryBus& memory) noexcept : mState(state), mMemory(memory) {}

    CtrThumbRunResult Run(uint32_t maxInstructions) noexcept {
        CtrThumbRunResult result;
        mPc = mState.r[kPc] & ~1U;
        mState.cpsr |= kThumbBit;
        while (result.Instructions < maxInstructions) {
            uint16_t hw = 0;
            if (!mMemory.Read16(mPc, &hw)) {
                return Stop(result, CtrThumbStop::MemoryFault, mPc, mPc);
            }
            ++result.Instructions;
            mNext = mPc + 2U;
            mStop = false;
            Execute(hw);
            if (mStop) {
                result.Stop = mStopKind;
                result.Detail = mDetail;
                return result;
            }
            mPc = mNext;
        }
        mState.r[kPc] = mPc | 1U;
        result.Stop = CtrThumbStop::InstructionLimit;
        return result;
    }

  private:
    CtrThumbRunResult Stop(CtrThumbRunResult result, CtrThumbStop stop, uint32_t at, uint32_t detail) noexcept {
        mState.r[kPc] = at | 1U;
        result.Stop = stop;
        result.Detail = detail;
        return result;
    }

    void StopAt(CtrThumbStop stop, uint32_t detail) noexcept {
        mStop = true;
        mStopKind = stop;
        mDetail = detail;
        mState.r[kPc] = mPc | 1U;
    }

    // A branch that may change state (BX, BLX, POP/LDR to PC in ARMv5T+).
    void ExchangeTo(uint32_t target) noexcept {
        if ((target & 1U) != 0U) {
            mNext = target & ~1U;
            return;
        }
        // ARM state: word-aligned target (bit 1 set is UNPREDICTABLE; the
        // ARM11 ignores it).
        mStop = true;
        mStopKind = CtrThumbStop::ArmState;
        mDetail = 0;
        mState.cpsr &= ~kThumbBit;
        mState.r[kPc] = target & ~3U;
    }

    uint32_t ReadReg(uint32_t r) const noexcept { return r == kPc ? mPc + 4U : mState.r[r]; }

    bool Load32(uint32_t address, uint32_t* value) noexcept { return Check(mMemory.Read32(address, value), address); }
    bool Load16(uint32_t address, uint16_t* value) noexcept { return Check(mMemory.Read16(address, value), address); }
    bool Load8(uint32_t address, uint8_t* value) noexcept { return Check(mMemory.Read8(address, value), address); }
    bool Store32(uint32_t address, uint32_t value) noexcept { return Check(mMemory.Write32(address, value), address); }
    bool Store16(uint32_t address, uint16_t value) noexcept { return Check(mMemory.Write16(address, value), address); }
    bool Store8(uint32_t address, uint8_t value) noexcept { return Check(mMemory.Write8(address, value), address); }

    bool Check(bool ok, uint32_t address) noexcept {
        if (!ok) {
            StopAt(CtrThumbStop::MemoryFault, address);
        }
        return ok;
    }

    void Execute(uint16_t hw) noexcept {
        const uint32_t rd = hw & 7U;
        const uint32_t rn = (hw >> 3U) & 7U;
        switch (hw >> 13U) {
        case 0: ShiftAddSub(hw, rd, rn); return;
        case 1: Immediate8(hw); return;
        case 2: Group010(hw, rd, rn); return;
        case 3: LoadStoreImmediate(hw, rd, rn); return;
        case 4: Group100(hw, rd, rn); return;
        case 5: Group101(hw, rd); return;
        case 6: Group110(hw); return;
        default: Group111(hw); return;
        }
    }

    void ShiftAddSub(uint16_t hw, uint32_t rd, uint32_t rm) noexcept {
        const uint32_t op = (hw >> 11U) & 3U;
        const uint32_t imm5 = (hw >> 6U) & 31U;
        const uint32_t value = mState.r[rm];
        uint32_t result = 0;
        switch (op) {
        case 0: // LSL #imm (MOV when 0)
            if (imm5 == 0U) {
                result = value;
            } else {
                SetC(mState, ((value >> (32U - imm5)) & 1U) != 0U);
                result = value << imm5;
            }
            break;
        case 1: { // LSR #imm, 0 = 32
            const uint32_t n = imm5 == 0U ? 32U : imm5;
            SetC(mState, ((uint64_t{value} >> (n - 1U)) & 1U) != 0U);
            result = n == 32U ? 0U : value >> n;
            break;
        }
        case 2: { // ASR #imm, 0 = 32
            const uint32_t n = imm5 == 0U ? 32U : imm5;
            SetC(mState, ((static_cast<int64_t>(static_cast<int32_t>(value)) >> (n - 1U)) & 1) != 0);
            result = static_cast<uint32_t>(static_cast<int64_t>(static_cast<int32_t>(value)) >> (n == 32U ? 31U : n));
            break;
        }
        default: { // ADD/SUB register or 3-bit immediate
            const uint32_t rnIndex = (hw >> 3U) & 7U;
            const uint32_t operand = (hw & 0x0400U) != 0U ? ((hw >> 6U) & 7U) : mState.r[(hw >> 6U) & 7U];
            const uint32_t a = mState.r[rnIndex];
            mState.r[rd] = (hw & 0x0200U) != 0U ? AddWithCarry(mState, a, ~operand, true, true)
                                                : AddWithCarry(mState, a, operand, false, true);
            return;
        }
        }
        SetNz(mState, result);
        mState.r[rd] = result;
    }

    void Immediate8(uint16_t hw) noexcept {
        const uint32_t r = (hw >> 8U) & 7U;
        const uint32_t imm = hw & 0xFFU;
        switch ((hw >> 11U) & 3U) {
        case 0: mState.r[r] = imm; SetNz(mState, imm); return;           // MOV
        case 1: AddWithCarry(mState, mState.r[r], ~imm, true, true); return; // CMP
        case 2: mState.r[r] = AddWithCarry(mState, mState.r[r], imm, false, true); return; // ADD
        default: mState.r[r] = AddWithCarry(mState, mState.r[r], ~imm, true, true); return; // SUB
        }
    }

    void Group010(uint16_t hw, uint32_t rd, uint32_t rm) noexcept {
        if ((hw & 0xFC00U) == 0x4000U) {
            DataProcessing((hw >> 6U) & 15U, rd, rm);
            return;
        }
        if ((hw & 0xFC00U) == 0x4400U) {
            HighRegister(hw);
            return;
        }
        if ((hw & 0xF800U) == 0x4800U) { // LDR Rd, [PC, #imm8*4]
            const uint32_t address = ((mPc + 4U) & ~3U) + (hw & 0xFFU) * 4U;
            uint32_t value = 0;
            if (Load32(address, &value)) {
                mState.r[(hw >> 8U) & 7U] = value;
            }
            return;
        }
        // 0101 opB Rm Rn Rd: register offset.
        const uint32_t address = mState.r[rm] + mState.r[(hw >> 6U) & 7U];
        switch ((hw >> 9U) & 7U) {
        case 0: Store32(address, mState.r[rd]); return;
        case 1: Store16(address, static_cast<uint16_t>(mState.r[rd])); return;
        case 2: Store8(address, static_cast<uint8_t>(mState.r[rd])); return;
        case 3: { uint8_t v = 0; if (Load8(address, &v)) mState.r[rd] = static_cast<uint32_t>(static_cast<int8_t>(v)); return; }
        case 4: { uint32_t v = 0; if (Load32(address, &v)) mState.r[rd] = v; return; }
        case 5: { uint16_t v = 0; if (Load16(address, &v)) mState.r[rd] = v; return; }
        case 6: { uint8_t v = 0; if (Load8(address, &v)) mState.r[rd] = v; return; }
        default: { uint16_t v = 0; if (Load16(address, &v)) mState.r[rd] = static_cast<uint32_t>(static_cast<int16_t>(v)); return; }
        }
    }

    void DataProcessing(uint32_t op, uint32_t rd, uint32_t rm) noexcept {
        const uint32_t a = mState.r[rd];
        const uint32_t b = mState.r[rm];
        uint32_t result = 0;
        switch (op) {
        case 0x0: result = a & b; break;
        case 0x1: result = a ^ b; break;
        case 0x2: result = ShiftByRegister(mState, 0, a, b); break;
        case 0x3: result = ShiftByRegister(mState, 1, a, b); break;
        case 0x4: result = ShiftByRegister(mState, 2, a, b); break;
        case 0x5: mState.r[rd] = AddWithCarry(mState, a, b, Carry(mState), true); return;
        case 0x6: mState.r[rd] = AddWithCarry(mState, a, ~b, Carry(mState), true); return;
        case 0x7: result = ShiftByRegister(mState, 3, a, b); break;
        case 0x8: SetNz(mState, a & b); return;                                   // TST
        case 0x9: mState.r[rd] = AddWithCarry(mState, 0U, ~b, true, true); return; // NEG (RSB #0)
        case 0xA: AddWithCarry(mState, a, ~b, true, true); return;               // CMP
        case 0xB: AddWithCarry(mState, a, b, false, true); return;               // CMN
        case 0xC: result = a | b; break;
        case 0xD: result = a * b; break;                                          // MUL: C, V unchanged
        case 0xE: result = a & ~b; break;
        default: result = ~b; break;                                              // MVN
        }
        SetNz(mState, result);
        mState.r[rd] = result;
    }

    void HighRegister(uint16_t hw) noexcept {
        const uint32_t op = (hw >> 8U) & 3U;
        const uint32_t rm = (hw >> 3U) & 15U;
        const uint32_t rd = ((hw >> 4U) & 8U) | (hw & 7U);
        const uint32_t value = ReadReg(rm);
        switch (op) {
        case 0: { // ADD Rd, Rm (no flags)
            const uint32_t result = ReadReg(rd) + value;
            if (rd == kPc) {
                mNext = result & ~1U;
            } else {
                mState.r[rd] = result;
            }
            return;
        }
        case 1: // CMP Rn, Rm
            AddWithCarry(mState, ReadReg(rd), ~value, true, true);
            return;
        case 2: // MOV Rd, Rm (no flags)
            if (rd == kPc) {
                mNext = value & ~1U;
            } else {
                mState.r[rd] = value;
            }
            return;
        default: // BX / BLX Rm
            if ((hw & 0x0080U) != 0U) {
                mState.r[kLr] = (mPc + 2U) | 1U;
            }
            ExchangeTo(value);
            return;
        }
    }

    void LoadStoreImmediate(uint16_t hw, uint32_t rd, uint32_t rn) noexcept {
        const uint32_t imm5 = (hw >> 6U) & 31U;
        const uint32_t base = mState.r[rn];
        switch ((hw >> 11U) & 3U) {
        case 0: Store32(base + imm5 * 4U, mState.r[rd]); return;
        case 1: { uint32_t v = 0; if (Load32(base + imm5 * 4U, &v)) mState.r[rd] = v; return; }
        case 2: Store8(base + imm5, static_cast<uint8_t>(mState.r[rd])); return;
        default: { uint8_t v = 0; if (Load8(base + imm5, &v)) mState.r[rd] = v; return; }
        }
    }

    void Group100(uint16_t hw, uint32_t rd, uint32_t rn) noexcept {
        if ((hw & 0x1000U) == 0U) { // STRH / LDRH #imm5*2
            const uint32_t address = mState.r[rn] + ((hw >> 6U) & 31U) * 2U;
            if ((hw & 0x0800U) == 0U) {
                Store16(address, static_cast<uint16_t>(mState.r[rd]));
            } else {
                uint16_t v = 0;
                if (Load16(address, &v)) mState.r[rd] = v;
            }
            return;
        }
        // STR / LDR Rd, [SP, #imm8*4]
        const uint32_t r = (hw >> 8U) & 7U;
        const uint32_t address = mState.r[kSp] + (hw & 0xFFU) * 4U;
        if ((hw & 0x0800U) == 0U) {
            Store32(address, mState.r[r]);
        } else {
            uint32_t v = 0;
            if (Load32(address, &v)) mState.r[r] = v;
        }
    }

    void Group101(uint16_t hw, uint32_t rd) noexcept {
        if ((hw & 0x1000U) == 0U) { // ADR / ADD Rd, SP, #imm8*4
            const uint32_t r = (hw >> 8U) & 7U;
            const uint32_t offset = (hw & 0xFFU) * 4U;
            mState.r[r] = (hw & 0x0800U) == 0U ? ((mPc + 4U) & ~3U) + offset : mState.r[kSp] + offset;
            return;
        }
        // 1011 ...: miscellaneous
        if ((hw & 0xFF00U) == 0xB000U) { // ADD/SUB SP, #imm7*4
            const uint32_t offset = (hw & 0x7FU) * 4U;
            mState.r[kSp] = (hw & 0x0080U) != 0U ? mState.r[kSp] - offset : mState.r[kSp] + offset;
            return;
        }
        if ((hw & 0xFF00U) == 0xB200U) { // SXTH, SXTB, UXTH, UXTB
            const uint32_t value = mState.r[(hw >> 3U) & 7U];
            switch ((hw >> 6U) & 3U) {
            case 0: mState.r[rd] = static_cast<uint32_t>(static_cast<int16_t>(value)); return;
            case 1: mState.r[rd] = static_cast<uint32_t>(static_cast<int8_t>(value)); return;
            case 2: mState.r[rd] = value & 0xFFFFU; return;
            default: mState.r[rd] = value & 0xFFU; return;
            }
        }
        if ((hw & 0xF600U) == 0xB400U) {
            if ((hw & 0x0800U) == 0U) {
                Push(hw);
            } else {
                Pop(hw);
            }
            return;
        }
        if ((hw & 0xFF00U) == 0xBA00U) { // REV, REV16, (undefined), REVSH
            const uint32_t value = mState.r[(hw >> 3U) & 7U];
            switch ((hw >> 6U) & 3U) {
            case 0:
                mState.r[rd] = (value >> 24U) | ((value >> 8U) & 0xFF00U) | ((value << 8U) & 0xFF0000U) | (value << 24U);
                return;
            case 1:
                mState.r[rd] = ((value >> 8U) & 0x00FF00FFU) | ((value << 8U) & 0xFF00FF00U);
                return;
            case 3: {
                const uint16_t swapped = static_cast<uint16_t>(((value >> 8U) & 0xFFU) | ((value & 0xFFU) << 8U));
                mState.r[rd] = static_cast<uint32_t>(static_cast<int16_t>(swapped));
                return;
            }
            default:
                StopAt(CtrThumbStop::Undefined, hw);
                return;
            }
        }
        if ((hw & 0xFFE8U) == 0xB660U) { // CPS: no effect in user mode
            return;
        }
        if ((hw & 0xFF00U) == 0xBE00U) { // BKPT
            StopAt(CtrThumbStop::Breakpoint, hw & 0xFFU);
            return;
        }
        StopAt(CtrThumbStop::Undefined, hw); // SETEND and the unallocated encodings
    }

    void Push(uint16_t hw) noexcept {
        const uint32_t list = (hw & 0xFFU) | ((hw & 0x0100U) != 0U ? (1U << kLr) : 0U);
        uint32_t count = 0;
        for (uint32_t r = 0; r < 16U; ++r) count += (list >> r) & 1U;
        if (count == 0U) {
            StopAt(CtrThumbStop::Undefined, hw); // UNPREDICTABLE
            return;
        }
        const uint32_t start = mState.r[kSp] - count * 4U;
        uint32_t address = start;
        for (uint32_t r = 0; r < 16U; ++r) {
            if (((list >> r) & 1U) != 0U) {
                if (!Store32(address & ~3U, mState.r[r])) return;
                address += 4U;
            }
        }
        mState.r[kSp] = start;
    }

    void Pop(uint16_t hw) noexcept {
        const uint32_t list = (hw & 0xFFU) | ((hw & 0x0100U) != 0U ? (1U << kPc) : 0U);
        if (list == 0U) {
            StopAt(CtrThumbStop::Undefined, hw); // UNPREDICTABLE
            return;
        }
        uint32_t values[16]{};
        uint32_t address = mState.r[kSp];
        for (uint32_t r = 0; r < 16U; ++r) {
            if (((list >> r) & 1U) != 0U) {
                if (!Load32(address & ~3U, &values[r])) return; // nothing written yet
                address += 4U;
            }
        }
        for (uint32_t r = 0; r < 8U; ++r) {
            if (((list >> r) & 1U) != 0U) mState.r[r] = values[r];
        }
        mState.r[kSp] = address;
        if ((list & (1U << kPc)) != 0U) {
            ExchangeTo(values[kPc]); // ARMv5T and later: bit 0 selects the state
        }
    }

    void Group110(uint16_t hw) noexcept {
        if ((hw & 0x1000U) == 0U) {
            MultipleTransfer(hw);
            return;
        }
        const uint32_t cond = (hw >> 8U) & 15U;
        if (cond == 0xFU) { // SVC #imm8
            StopAt(CtrThumbStop::Svc, hw & 0xFFU);
            return;
        }
        if (cond == 0xEU) { // UDF
            StopAt(CtrThumbStop::Undefined, hw);
            return;
        }
        if (ConditionPassed(cond, mState.cpsr)) {
            const int32_t offset = static_cast<int8_t>(hw & 0xFFU) * 2;
            mNext = mPc + 4U + static_cast<uint32_t>(offset);
        }
    }

    void MultipleTransfer(uint16_t hw) noexcept {
        const uint32_t rn = (hw >> 8U) & 7U;
        const uint32_t list = hw & 0xFFU;
        if (list == 0U) {
            StopAt(CtrThumbStop::Undefined, hw); // UNPREDICTABLE
            return;
        }
        uint32_t address = mState.r[rn];
        if ((hw & 0x0800U) == 0U) { // STMIA Rn!, {list}
            for (uint32_t r = 0; r < 8U; ++r) {
                if (((list >> r) & 1U) != 0U) {
                    if (!Store32(address & ~3U, mState.r[r])) return;
                    address += 4U;
                }
            }
            mState.r[rn] = address;
            return;
        }
        uint32_t values[8]{};
        for (uint32_t r = 0; r < 8U; ++r) {
            if (((list >> r) & 1U) != 0U) {
                if (!Load32(address & ~3U, &values[r])) return;
                address += 4U;
            }
        }
        for (uint32_t r = 0; r < 8U; ++r) {
            if (((list >> r) & 1U) != 0U) mState.r[r] = values[r];
        }
        if (((list >> rn) & 1U) == 0U) { // LDMIA writes back unless Rn is loaded
            mState.r[rn] = address;
        }
    }

    void Group111(uint16_t hw) noexcept {
        const uint32_t imm11 = hw & 0x7FFU;
        switch ((hw >> 11U) & 3U) {
        case 0: { // B #imm11
            const int32_t offset = (static_cast<int32_t>(imm11 << 21U) >> 21) * 2;
            mNext = mPc + 4U + static_cast<uint32_t>(offset);
            return;
        }
        case 1: { // BLX suffix: to ARM at (LR + imm10*4) & ~3
            if ((hw & 1U) != 0U) {
                StopAt(CtrThumbStop::Undefined, hw);
                return;
            }
            const uint32_t target = (mState.r[kLr] + (imm11 << 1U)) & ~3U;
            mState.r[kLr] = (mPc + 2U) | 1U;
            ExchangeTo(target);
            return;
        }
        case 2: { // BL/BLX prefix: LR = PC + (signed imm11 << 12)
            const int32_t offset = (static_cast<int32_t>(imm11 << 21U) >> 21) * 4096;
            mState.r[kLr] = mPc + 4U + static_cast<uint32_t>(offset);
            return;
        }
        default: { // BL suffix
            const uint32_t target = mState.r[kLr] + (imm11 << 1U);
            mState.r[kLr] = (mPc + 2U) | 1U;
            mNext = target & ~1U;
            return;
        }
        }
    }

    GuestState& mState;
    MemoryBus& mMemory;
    uint32_t mPc = 0;
    uint32_t mNext = 0;
    bool mStop = false;
    CtrThumbStop mStopKind = CtrThumbStop::InstructionLimit;
    uint32_t mDetail = 0;
};

} // namespace

CtrThumbRunResult RunCtrThumb(GuestState& state, MemoryBus& memory, uint32_t maxInstructions) noexcept {
    return Interpreter(state, memory).Run(maxInstructions);
}

} // namespace Sm3dlNativeGame
