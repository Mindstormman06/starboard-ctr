#pragma once

// CPU evaluation of a PICA200 vertex program, for the few draws whose screen
// position the host needs before the GPU runs them (2D interface sprites of a
// title's lower screen: tens of vertices per frame). The GPU still draws every
// vertex with the translated shader; nothing here feeds rasterization.
//
// Encodings and behaviour follow 3dbrew's "Shader Instruction Set" page and
// were compared with Azahar's shader_interpreter.cpp:
//  - instruction formats 1, 1i, 1u, 1c, 2, 3, 5 and 5i, operand descriptors;
//  - relative addressing of float uniforms through a0.x, a0.y and aL: an
//    offset outside [-128, 127] is not applied, the sum is masked with 0x7F
//    and an index above 95 reads (1, 1, 1, 1);
//  - control flow with the three hardware stacks (CALL 4 deep, IF 8 deep,
//    LOOP 4 deep, the oldest entry is discarded on overflow), checked after
//    every instruction with the priority LOOP, IF, CALL, jump;
//  - inf * 0 = 0 in MUL, DP3, DP4, DPH and MAD.
// Where the two sources differ, 3dbrew's hardware observations are used:
// DST/DSTI are implemented (Azahar's interpreter leaves them out) and the
// comparison operators 6 and 7 are always true (Azahar leaves the flag as it
// was).
//
// Not modelled: the 24-bit float format (values are host floats, so results
// can differ in the last bits and subnormals are not flushed), LITP, the
// geometry shader opcodes EMIT and SETEMIT, and opcodes 3dbrew lists as
// unknown. Those opcodes, a program counter outside the program, BREAK with
// no LOOP open and a program that does not reach END within the step budget
// end the evaluation with Completed = false.

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <span>
#include <vector>

namespace Sm3dlNativeGame {

// Optional row tracking (the in-between sampler's 2D layer rule): for every
// register component, the float uniform rows its value was computed from.
// A uniform read through an address register also depends on the rows the
// address came from. A compare result used by a conditional branch, call,
// jump or break makes every later write depend on its rows as well (a
// conservative stand-in for the code it chose). After the run:
//  - Outputs: the rows of each output register component;
//  - Discrete: rows that reached an address register or a branch condition
//    (an index or a choice; blending such a row has no meaning);
//  - Read: every row the program read.
struct PicaVertexProgramCpuTaint {
    using Rows = std::array<uint64_t, 2>;
    std::array<std::array<Rows, 4>, 16> Outputs{};
    Rows Discrete{};
    Rows Read{};
};

struct PicaVertexProgramCpuInput {
    std::span<const uint32_t> Program;
    std::span<const uint32_t> Swizzles;
    const std::array<std::array<float, 4>, 96>* FloatUniforms = nullptr;
    const std::array<std::array<uint8_t, 4>, 4>* IntegerUniforms = nullptr;
    const std::array<bool, 16>* BooleanUniforms = nullptr;
    uint32_t EntryPoint = 0;
    // Optional: bit n is set when the program reads float uniform n (a
    // caller that keeps results can then compare only the uniforms a result
    // depends on). Bits are only ever added.
    std::array<uint64_t, 2>* FloatUniformReads = nullptr;
    // Optional: row tracking (PicaVertexProgramCpuTaint), cleared by the
    // evaluation.
    PicaVertexProgramCpuTaint* Taint = nullptr;
    // Optional exact mutation identities (for example
    // Sm3dlPicaSharedArray::MutationIdentity()). When non-zero, a decoded
    // cache slot with the same identities and word counts skips memcmp.
    uint64_t ProgramIdentity = 0;
    uint64_t SwizzleIdentity = 0;
};

struct PicaVertexProgramCpuResult {
    std::array<std::array<float, 4>, 16> Outputs{};
    bool Completed = false;
};

namespace PicaVertexProgramCpuDetail {

using Vector = std::array<float, 4>;
using Rows = PicaVertexProgramCpuTaint::Rows;
using RowVector = std::array<Rows, 4>;

// Instructions one vertex may execute before the evaluation gives up.
inline constexpr uint32_t kMaximumSteps = 20000U;
inline constexpr Vector kOnesVector{1.0F, 1.0F, 1.0F, 1.0F};

// The PICA multiplies infinity by zero to zero; NaN operands stay NaN.
[[nodiscard]] inline float Multiply(float a, float b) noexcept {
    const float product = a * b;
    if (!std::isnan(product)) [[likely]] return product;
    return (!std::isnan(a) && !std::isnan(b)) ? 0.0F : product;
}

#if defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
[[nodiscard]] inline Vector MulSlow(const Vector& a, const Vector& b) noexcept {
    return {Multiply(a[0], b[0]), Multiply(a[1], b[1]), Multiply(a[2], b[2]), Multiply(a[3], b[3])};
}

#if defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
[[nodiscard]] inline Vector MadSlow(const Vector& a, const Vector& b, const Vector& c) noexcept {
    return {Multiply(a[0], b[0]) + c[0], Multiply(a[1], b[1]) + c[1],
            Multiply(a[2], b[2]) + c[2], Multiply(a[3], b[3]) + c[3]};
}

#if defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
[[nodiscard]] inline float Dp4Slow(const Vector& a, const Vector& b) noexcept {
    return Multiply(a[0], b[0]) + Multiply(a[1], b[1]) + Multiply(a[2], b[2]) + Multiply(a[3], b[3]);
}

#if defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
[[nodiscard]] inline float Dp3Slow(const Vector& a, const Vector& b) noexcept {
    return Multiply(a[0], b[0]) + Multiply(a[1], b[1]) + Multiply(a[2], b[2]);
}

#if defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
[[nodiscard]] inline float DphSlow(const Vector& a, const Vector& b) noexcept {
    return Multiply(a[0], b[0]) + Multiply(a[1], b[1]) + Multiply(a[2], b[2]) + b[3];
}

[[nodiscard]] inline Rows Union(const Rows& a, const Rows& b) noexcept {
    return {a[0] | b[0], a[1] | b[1]};
}

// A hardware control-flow stack: pushing onto a full stack discards the
// oldest entry.
template <typename Entry, size_t Capacity>
class RingStack {
  public:
    void Push(const Entry& entry) noexcept {
        if (mCount == Capacity) {
            for (size_t index = 1; index < Capacity; ++index) mEntries[index - 1U] = mEntries[index];
            mEntries[Capacity - 1U] = entry;
            return;
        }
        mEntries[mCount++] = entry;
    }
    void Pop() noexcept { --mCount; }
    [[nodiscard]] bool Empty() const noexcept { return mCount == 0U; }
    [[nodiscard]] size_t Size() const noexcept { return mCount; }
    [[nodiscard]] Entry& Top() noexcept { return mEntries[mCount - 1U]; }

  private:
    std::array<Entry, Capacity> mEntries;
    size_t mCount = 0;
};

struct CallEntry {
    uint32_t EndAddress = 0;
    uint32_t ReturnAddress = 0;
};

struct IfEntry {
    uint32_t ElseAddress = 0;
    uint32_t EndAddress = 0;
};

struct LoopEntry {
    uint32_t EntryAddress = 0;
    uint32_t EndAddress = 0;
    uint8_t Remaining = 0;
    uint8_t Increment = 0;
    uint8_t PreviousCounter = 0;
};

enum class DecodedOp : uint8_t {
    // Binary ops taking OperandRef(Src[0]) and OperandRef(Src[1]):
    Dp4,
    Dp3,
    Dph,
    Mul,
    Add,
    Max,
    Min,
    Sge,
    Slt,
    Dst,
    // Ternary / unary / special data ops:
    Mad,
    MovFast, // WriteMask == 0xF && Src[0].IdentityPos
    Mov,
    Mova,
    Flr,
    Ex2,
    Lg2,
    Rcp,
    Rsq,
    Cmp,
    Nop,
    // Control flow / invalid:
    End,
    Break,
    Breakc,
    Call,
    Callc,
    Callu,
    Ifu,
    Ifc,
    Loop,
    Jmpc,
    Jmpu,
    Invalid,
};

struct DecodedOperand {
    uint8_t Reg = 0;         // 0..15 input, 16..31 temp, 32..127 float uniform
    uint8_t AddrReg = 0;     // 0 none, 1 a0.x, 2 a0.y, 3 aL (0 whenever Reg < 32)
    uint8_t Negate = 0;      // 0 or 1
    uint8_t IdentityPos = 0; // 1 iff !Negate && Swz == {0, 1, 2, 3}
    std::array<uint8_t, 4> Swz{0, 1, 2, 3};
};

struct DecodedInst {
    DecodedOp Op = DecodedOp::Invalid;
    uint8_t Dst = 0;         // 0..15 out, 16..31 temp; for Cmp: cmpOpX
    uint8_t WriteMask = 0;   // 0..0xF; for Cmp: cmpOpY; for Cond: condOp|(refX<<2)|(refY<<3); for Jmpu: expected
    uint8_t UniformId = 0;   // bool uniform 0..15 or int uniform 0..3
    uint16_t Target = 0;     // 12-bit branch/call target
    uint16_t EndOrCount = 0; // destination + count (or destination + 1 for LOOP)
    std::array<DecodedOperand, 3> Src{};
};
static_assert(sizeof(DecodedInst) == 32U);

struct OutputSlice {
    uint8_t OutputReg = 0;
    bool Valid = false;
    bool NeedsTargetZero = true;
    uint16_t TempZeroMask = 0;
    std::vector<DecodedInst> Insts;
};

struct FlatVariant {
    uint32_t EntryPoint = 0;
    uint16_t BoolMask = 0;
    bool Valid = false;
    bool StraightLine = false;
    bool HasMova = false;
    bool StaticTaintReady = false;
    uint16_t TempZeroMask = 0;
    uint16_t OutputZeroMask = 0xFFFFU;
    std::vector<DecodedInst> Insts;
    std::array<OutputSlice, 4> Slices{};
    uint8_t SliceMru = 0;
    uint8_t SliceNext = 0;
    Rows StaticReadMask{};
    std::unique_ptr<PicaVertexProgramCpuTaint> StaticTaint;
};

struct DecodedProgram {
    std::vector<uint32_t> CodeWords;
    std::vector<uint32_t> SwizzleWords;
    std::vector<DecodedInst> Insts;
    uint64_t QuickKey = 0;
    uint64_t ProgramIdentity = 0;
    uint64_t SwizzleIdentity = 0;
    uint8_t TempInitCount = 0;
    bool HasBranches = false;
    std::array<FlatVariant, 16> FlatCache{};
    uint8_t FlatMru = 0;
    uint8_t FlatNext = 0;
};

[[nodiscard]] inline DecodedOperand MakeOperand(uint32_t reg, uint32_t addrReg, uint32_t descriptor,
                                                unsigned operandIndex, int& maxTemp) noexcept {
    DecodedOperand op;
    op.Reg = static_cast<uint8_t>(reg);
    op.AddrReg = reg >= 0x20U ? static_cast<uint8_t>(addrReg) : 0U;
    if (reg >= 0x10U && reg < 0x20U) {
        maxTemp = std::max(maxTemp, static_cast<int>(reg - 0x10U));
    }
    const uint32_t base = 4U + 9U * operandIndex;
    op.Negate = static_cast<uint8_t>((descriptor >> base) & 1U);
    const uint32_t selectors = (descriptor >> (base + 1U)) & 0xFFU;
    for (unsigned c = 0; c < 4U; ++c) {
        op.Swz[c] = static_cast<uint8_t>((selectors >> ((3U - c) * 2U)) & 3U);
    }
    op.IdentityPos = (op.Negate == 0U && selectors == 0x1BU) ? 1U : 0U;
    return op;
}

[[nodiscard]] inline uint8_t ScalarWriteLane(uint8_t mask) noexcept {
    switch (mask) {
    case 0x8U: return 0U;
    case 0x4U: return 1U;
    case 0x2U: return 2U;
    case 0x1U: return 3U;
    default: return 4U;
    }
}

inline void DecodeProgramInto(std::span<const uint32_t> code, std::span<const uint32_t> swizzles,
                              uint64_t quickKey, uint64_t programIdentity, uint64_t swizzleIdentity,
                              DecodedProgram& out) {
    out.CodeWords.assign(code.begin(), code.end());
    out.SwizzleWords.assign(swizzles.begin(), swizzles.end());
    out.Insts.resize(code.size());
    out.QuickKey = quickKey;
    out.ProgramIdentity = programIdentity;
    out.SwizzleIdentity = swizzleIdentity;
    int maxTemp = -1;
    bool hasBranches = false;

    const auto swzDesc = [&](uint32_t id) noexcept -> uint32_t {
        return id < swizzles.size() ? swizzles[id] : 0U;
    };
    const auto noteDstTemp = [&](uint32_t dst) noexcept {
        if (dst >= 0x10U && dst < 0x20U) {
            maxTemp = std::max(maxTemp, static_cast<int>(dst - 0x10U));
        }
    };
    const auto packCond = [](uint32_t word) noexcept -> uint8_t {
        return static_cast<uint8_t>(((word >> 22U) & 3U) | (((word >> 25U) & 1U) << 2U) |
                                    (((word >> 24U) & 1U) << 3U));
    };

    for (size_t pc = 0; pc < code.size(); ++pc) {
        const uint32_t word = code[pc];
        const uint32_t opcode = word >> 26U;
        DecodedInst inst{};
        if (opcode >= 0x30U) {
            const bool inverted = opcode < 0x38U;
            const uint32_t desc = swzDesc(word & 0x1FU);
            const uint32_t dst = (word >> 24U) & 0x1FU;
            const uint32_t addr = (word >> 22U) & 3U;
            const uint32_t s1 = (word >> 17U) & 0x1FU;
            const uint32_t s2 = inverted ? (word >> 12U) & 0x1FU : (word >> 10U) & 0x7FU;
            const uint32_t s3 = inverted ? (word >> 5U) & 0x7FU : (word >> 5U) & 0x1FU;
            inst.Op = DecodedOp::Mad;
            inst.Dst = static_cast<uint8_t>(dst);
            inst.WriteMask = static_cast<uint8_t>(desc & 0xFU);
            inst.Src[0] = MakeOperand(s1, 0U, desc, 0U, maxTemp);
            inst.Src[1] = MakeOperand(s2, inverted ? 0U : addr, desc, 1U, maxTemp);
            inst.Src[2] = MakeOperand(s3, inverted ? addr : 0U, desc, 2U, maxTemp);
            noteDstTemp(dst);
        } else if (opcode == 0x2EU || opcode == 0x2FU) {
            const uint32_t desc = swzDesc(word & 0x7FU);
            const uint32_t addr = (word >> 19U) & 3U;
            inst.Op = DecodedOp::Cmp;
            inst.Dst = static_cast<uint8_t>((word >> 24U) & 7U);
            inst.WriteMask = static_cast<uint8_t>((word >> 21U) & 7U);
            inst.Src[0] = MakeOperand((word >> 12U) & 0x7FU, addr, desc, 0U, maxTemp);
            inst.Src[1] = MakeOperand((word >> 7U) & 0x1FU, 0U, desc, 1U, maxTemp);
        } else if (opcode >= 0x20U) {
            const uint32_t destination = (word >> 10U) & 0xFFFU;
            const uint32_t count = word & 0xFFU;
            const uint32_t uniformId = (word >> 22U) & 0xFU;
            switch (opcode) {
            case 0x20:
                inst.Op = DecodedOp::Break;
                hasBranches = true;
                break;
            case 0x21:
                inst.Op = DecodedOp::Nop;
                break;
            case 0x22:
                inst.Op = DecodedOp::End;
                break;
            case 0x23:
                inst.Op = DecodedOp::Breakc;
                inst.WriteMask = packCond(word);
                hasBranches = true;
                break;
            case 0x24:
                inst.Op = DecodedOp::Call;
                inst.Target = static_cast<uint16_t>(destination);
                inst.EndOrCount = static_cast<uint16_t>(destination + count);
                hasBranches = true;
                break;
            case 0x25:
                inst.Op = DecodedOp::Callc;
                inst.WriteMask = packCond(word);
                inst.Target = static_cast<uint16_t>(destination);
                inst.EndOrCount = static_cast<uint16_t>(destination + count);
                hasBranches = true;
                break;
            case 0x26:
                inst.Op = DecodedOp::Callu;
                inst.UniformId = static_cast<uint8_t>(uniformId);
                inst.Target = static_cast<uint16_t>(destination);
                inst.EndOrCount = static_cast<uint16_t>(destination + count);
                hasBranches = true;
                break;
            case 0x27:
                inst.Op = DecodedOp::Ifu;
                inst.UniformId = static_cast<uint8_t>(uniformId);
                inst.Target = static_cast<uint16_t>(destination);
                inst.EndOrCount = static_cast<uint16_t>(destination + count);
                hasBranches = true;
                break;
            case 0x28:
                inst.Op = DecodedOp::Ifc;
                inst.WriteMask = packCond(word);
                inst.Target = static_cast<uint16_t>(destination);
                inst.EndOrCount = static_cast<uint16_t>(destination + count);
                hasBranches = true;
                break;
            case 0x29:
                inst.Op = DecodedOp::Loop;
                inst.UniformId = static_cast<uint8_t>(uniformId & 3U);
                inst.EndOrCount = static_cast<uint16_t>(destination + 1U);
                hasBranches = true;
                break;
            case 0x2C:
                inst.Op = DecodedOp::Jmpc;
                inst.WriteMask = packCond(word);
                inst.Target = static_cast<uint16_t>(destination);
                hasBranches = true;
                break;
            case 0x2D:
                inst.Op = DecodedOp::Jmpu;
                inst.UniformId = static_cast<uint8_t>(uniformId);
                inst.WriteMask = static_cast<uint8_t>((count & 1U) == 0U ? 1U : 0U);
                inst.Target = static_cast<uint16_t>(destination);
                hasBranches = true;
                break;
            default:
                inst.Op = DecodedOp::Invalid;
                break;
            }
        } else {
            const uint32_t desc = swzDesc(word & 0x7FU);
            const uint32_t dst = (word >> 21U) & 0x1FU;
            const uint32_t addr = (word >> 19U) & 3U;
            const bool inverted = opcode >= 0x18U && opcode <= 0x1BU;
            const uint32_t s1 = inverted ? (word >> 14U) & 0x1FU : (word >> 12U) & 0x7FU;
            const uint32_t s2 = inverted ? (word >> 7U) & 0x7FU : (word >> 7U) & 0x1FU;
            inst.Dst = static_cast<uint8_t>(dst);
            inst.WriteMask = static_cast<uint8_t>(desc & 0xFU);
            inst.Src[0] = MakeOperand(s1, inverted ? 0U : addr, desc, 0U, maxTemp);
            switch (opcode) {
            case 0x00: inst.Op = DecodedOp::Add; break;
            case 0x01:
                inst.Op = DecodedOp::Dp3;
                inst.UniformId = ScalarWriteLane(inst.WriteMask);
                break;
            case 0x02:
                inst.Op = DecodedOp::Dp4;
                inst.UniformId = ScalarWriteLane(inst.WriteMask);
                break;
            case 0x03: case 0x18:
                inst.Op = DecodedOp::Dph;
                inst.UniformId = ScalarWriteLane(inst.WriteMask);
                break;
            case 0x04: case 0x19: inst.Op = DecodedOp::Dst; break;
            case 0x05:
                inst.Op = DecodedOp::Ex2;
                inst.UniformId = ScalarWriteLane(inst.WriteMask);
                break;
            case 0x06:
                inst.Op = DecodedOp::Lg2;
                inst.UniformId = ScalarWriteLane(inst.WriteMask);
                break;
            case 0x08: inst.Op = DecodedOp::Mul; break;
            case 0x09: case 0x1A: inst.Op = DecodedOp::Sge; break;
            case 0x0A: case 0x1B: inst.Op = DecodedOp::Slt; break;
            case 0x0B: inst.Op = DecodedOp::Flr; break;
            case 0x0C: inst.Op = DecodedOp::Max; break;
            case 0x0D: inst.Op = DecodedOp::Min; break;
            case 0x0E:
                inst.Op = DecodedOp::Rcp;
                inst.UniformId = ScalarWriteLane(inst.WriteMask);
                break;
            case 0x0F:
                inst.Op = DecodedOp::Rsq;
                inst.UniformId = ScalarWriteLane(inst.WriteMask);
                break;
            case 0x12: inst.Op = DecodedOp::Mova; break;
            case 0x13:
                inst.Op = (inst.WriteMask == 0xFU && inst.Src[0].IdentityPos != 0U) ? DecodedOp::MovFast
                                                                                    : DecodedOp::Mov;
                break;
            default:
                inst.Op = DecodedOp::Invalid;
                break;
            }
            const bool binary = opcode == 0x00U || opcode == 0x01U || opcode == 0x02U || opcode == 0x03U ||
                                opcode == 0x04U || opcode == 0x08U || opcode == 0x09U || opcode == 0x0AU ||
                                opcode == 0x0CU || opcode == 0x0DU || inverted;
            if (binary) {
                inst.Src[1] = MakeOperand(s2, inverted ? addr : 0U, desc, 1U, maxTemp);
            }
            if (inst.Op != DecodedOp::Invalid && inst.Op != DecodedOp::Mova) {
                noteDstTemp(dst);
            }
        }
        out.Insts[pc] = inst;
    }
    out.TempInitCount = static_cast<uint8_t>(maxTemp + 1);
    out.HasBranches = hasBranches;
    out.FlatMru = 0U;
    out.FlatNext = 0U;
    for (auto& variant : out.FlatCache) {
        variant.Valid = false;
        variant.StraightLine = false;
        variant.HasMova = false;
        variant.StaticTaintReady = false;
        variant.StaticReadMask = {};
        variant.Insts.clear();
        for (auto& slice : variant.Slices) {
            slice.Valid = false;
            slice.Insts.clear();
        }
    }
}

[[nodiscard]] inline uint16_t PackBooleanUniformMask(const std::array<bool, 16>& bools) noexcept {
    uint16_t mask = 0U;
    for (unsigned b = 0; b < 16U; ++b) {
        if (bools[b]) mask |= static_cast<uint16_t>(1U << b);
    }
    return mask;
}

[[nodiscard]] inline unsigned DataOpSourceCount(DecodedOp op) noexcept {
    if (op <= DecodedOp::Dst || op == DecodedOp::Cmp) return 2U;
    if (op == DecodedOp::Mad) return 3U;
    if (op >= DecodedOp::MovFast && op <= DecodedOp::Rsq) return 1U;
    return 0U;
}

inline void ComputeZeroMasks(const std::vector<DecodedInst>& insts, uint16_t& tempZeroMask,
                             uint16_t& outZeroMask) noexcept {
    std::array<uint8_t, 16> tempWritten{};
    std::array<uint8_t, 16> outWritten{};
    tempZeroMask = 0U;
    for (const DecodedInst& inst : insts) {
        if (inst.Op == DecodedOp::End || inst.Op == DecodedOp::Nop) continue;
        const unsigned srcCount = DataOpSourceCount(inst.Op);
        for (unsigned s = 0; s < srcCount; ++s) {
            const DecodedOperand& src = inst.Src[s];
            if (src.Reg < 0x10U || src.Reg >= 0x20U) continue;
            const uint8_t t = static_cast<uint8_t>(src.Reg - 0x10U);
            uint8_t readLanes = 0U;
            if (inst.Op == DecodedOp::Ex2 || inst.Op == DecodedOp::Lg2 ||
                inst.Op == DecodedOp::Rcp || inst.Op == DecodedOp::Rsq) {
                readLanes = static_cast<uint8_t>(0x8U >> src.Swz[0]);
            } else if (inst.Op == DecodedOp::Mova) {
                if ((inst.WriteMask & 0x8U) != 0U) readLanes |= static_cast<uint8_t>(0x8U >> src.Swz[0]);
                if ((inst.WriteMask & 0x4U) != 0U) readLanes |= static_cast<uint8_t>(0x8U >> src.Swz[1]);
            } else if (inst.Op == DecodedOp::Cmp) {
                readLanes = static_cast<uint8_t>((0x8U >> src.Swz[0]) | (0x8U >> src.Swz[1]));
            } else {
                // OperandRef loads all 4 swizzled lanes into a Vector.
                readLanes = static_cast<uint8_t>((0x8U >> src.Swz[0]) | (0x8U >> src.Swz[1]) |
                                                 (0x8U >> src.Swz[2]) | (0x8U >> src.Swz[3]));
            }
            if ((readLanes & static_cast<uint8_t>(~tempWritten[t])) != 0U) {
                tempZeroMask |= static_cast<uint16_t>(1U << t);
            }
        }
        if (inst.Op != DecodedOp::Mova && inst.Op != DecodedOp::Cmp) {
            if (inst.Dst < 0x10U) {
                outWritten[inst.Dst] |= inst.WriteMask;
            } else {
                tempWritten[(inst.Dst - 0x10U) & 0xFU] |= inst.WriteMask;
            }
        }
    }
    outZeroMask = 0U;
    for (unsigned o = 0; o < 16U; ++o) {
        if (outWritten[o] != 0xFU) {
            outZeroMask |= static_cast<uint16_t>(1U << o);
        }
    }
}

inline void BuildFlatVariant(const DecodedProgram& prog, uint32_t entryPoint, uint16_t boolMask,
                             FlatVariant& out) {
    out.EntryPoint = entryPoint;
    out.BoolMask = boolMask;
    out.Valid = true;
    out.StraightLine = false;
    out.HasMova = false;
    out.StaticTaintReady = false;
    out.StaticReadMask = {};
    out.TempZeroMask = 0xFFFFU;
    out.OutputZeroMask = 0xFFFFU;
    out.Insts.clear();
    out.SliceMru = 0U;
    out.SliceNext = 0U;
    for (auto& slice : out.Slices) {
        slice.Valid = false;
        slice.Insts.clear();
    }

    const DecodedInst* const base = prog.Insts.data();
    const uint32_t codeSize = static_cast<uint32_t>(prog.Insts.size());
    if (entryPoint >= codeSize) return;

    RingStack<CallEntry, 4> calls;
    RingStack<IfEntry, 8> ifs;
    uint8_t activeScopes = 0U;
    uint32_t pc = entryPoint;
    constexpr uint32_t kMaxFlatSteps = 512U;

    for (uint32_t step = 0; step < kMaxFlatSteps; ++step) {
        if (pc >= codeSize) {
            out.Insts.clear();
            return;
        }
        const DecodedInst& inst = base[pc];
        const uint32_t next = pc + 1U;
        if (inst.Op == DecodedOp::End) {
            out.Insts.push_back(inst);
            out.StraightLine = true;
            ComputeZeroMasks(out.Insts, out.TempZeroMask, out.OutputZeroMask);
            return;
        }
        uint32_t target = next;
        if (inst.Op <= DecodedOp::Nop) {
            if (inst.Op != DecodedOp::Nop) {
                if (inst.Op == DecodedOp::Mova) {
                    out.HasMova = true;
                }
                out.Insts.push_back(inst);
            }
        } else {
            switch (inst.Op) {
            case DecodedOp::Call:
                calls.Push({inst.EndOrCount, next});
                activeScopes |= 1U;
                target = inst.Target;
                break;
            case DecodedOp::Callu:
                if (((boolMask >> inst.UniformId) & 1U) != 0U) {
                    calls.Push({inst.EndOrCount, next});
                    activeScopes |= 1U;
                    target = inst.Target;
                }
                break;
            case DecodedOp::Ifu:
                if (((boolMask >> inst.UniformId) & 1U) != 0U) {
                    ifs.Push({inst.Target, inst.EndOrCount});
                    activeScopes |= 2U;
                } else {
                    target = inst.Target;
                }
                break;
            case DecodedOp::Jmpu:
                if ((((boolMask >> inst.UniformId) & 1U) != 0U) == (inst.WriteMask != 0U)) {
                    target = inst.Target;
                }
                break;
            default:
                // Dynamic control flow (LOOP, IFC, CALLC, JMPC, BREAK, BREAKC)
                // or Invalid opcode: let RunGeneral execute verbatim.
                out.Insts.clear();
                return;
            }
        }
        pc = target;
        if (activeScopes != 0U) {
            if ((activeScopes & 1U) != 0U && calls.Top().EndAddress == next) {
                uint32_t callPc = next;
                for (unsigned popped = 0; popped < 4U; ++popped) {
                    if (calls.Empty() || calls.Top().EndAddress != callPc) break;
                    if (popped < 3U) {
                        pc = calls.Top().ReturnAddress;
                        callPc = pc;
                    }
                    calls.Pop();
                }
                if (calls.Empty()) activeScopes &= ~1U;
            }
            if ((activeScopes & 2U) != 0U && ifs.Top().ElseAddress == next) {
                pc = ifs.Top().EndAddress;
                ifs.Pop();
                if (ifs.Empty()) activeScopes &= ~2U;
            }
        }
    }
    out.Insts.clear();
}

[[nodiscard]] inline FlatVariant& GetFlatVariant(DecodedProgram& prog, uint32_t entryPoint,
                                                 uint16_t boolMask) {
    auto& mruEntry = prog.FlatCache[prog.FlatMru];
    if (mruEntry.Valid && mruEntry.EntryPoint == entryPoint && mruEntry.BoolMask == boolMask) [[likely]] {
        return mruEntry;
    }
    for (size_t i = 0; i < prog.FlatCache.size(); ++i) {
        if (i == prog.FlatMru) continue;
        auto& entry = prog.FlatCache[i];
        if (entry.Valid && entry.EntryPoint == entryPoint && entry.BoolMask == boolMask) {
            prog.FlatMru = static_cast<uint8_t>(i);
            return entry;
        }
    }
    const uint8_t slot = prog.FlatNext;
    prog.FlatNext = static_cast<uint8_t>((slot + 1U) % prog.FlatCache.size());
    BuildFlatVariant(prog, entryPoint, boolMask, prog.FlatCache[slot]);
    prog.FlatMru = slot;
    return prog.FlatCache[slot];
}

inline void BuildOutputSlice(const FlatVariant& variant, uint8_t targetOutReg, OutputSlice& slice) {
    slice.OutputReg = targetOutReg;
    slice.Valid = true;
    slice.Insts.clear();
    if (!variant.StraightLine || variant.Insts.empty()) {
        slice.NeedsTargetZero = true;
        slice.TempZeroMask = 0xFFFFU;
        return;
    }
    std::array<uint8_t, 16> liveTemp{};
    uint8_t liveTarget = 0xFU;
    uint8_t liveAddr = 0U; // bit 0: a0.x, bit 1: a0.y
    const auto markSrc = [&](const DecodedOperand& src, uint8_t usedLanes) noexcept {
        if (src.AddrReg == 1U) liveAddr |= 1U;
        else if (src.AddrReg == 2U) liveAddr |= 2U;
        if (src.Reg >= 0x10U && src.Reg < 0x20U) {
            liveTemp[src.Reg - 0x10U] |= usedLanes;
        }
    };
    const auto swzLanes = [](const DecodedOperand& src, uint8_t componentMask) noexcept -> uint8_t {
        uint8_t lanes = 0U;
        for (unsigned c = 0; c < 4U; ++c) {
            if ((componentMask & (0x8U >> c)) != 0U) {
                lanes |= static_cast<uint8_t>(0x8U >> src.Swz[c]);
            }
        }
        return lanes;
    };

    const size_t n = variant.Insts.size();
    for (size_t i = n; i-- > 0U;) {
        const DecodedInst& inst = variant.Insts[i];
        if (inst.Op == DecodedOp::End || inst.Op == DecodedOp::Nop || inst.Op == DecodedOp::Cmp) {
            continue;
        }
        if (inst.Op == DecodedOp::Mova) {
            const uint8_t writesAddr = static_cast<uint8_t>(((inst.WriteMask & 0x8U) != 0U ? 1U : 0U) |
                                                            ((inst.WriteMask & 0x4U) != 0U ? 2U : 0U));
            const uint8_t usedAddr = liveAddr & writesAddr;
            if (usedAddr == 0U) continue;
            liveAddr &= static_cast<uint8_t>(~writesAddr);
            uint8_t compMask = 0U;
            if ((usedAddr & 1U) != 0U) compMask |= 0x8U;
            if ((usedAddr & 2U) != 0U) compMask |= 0x4U;
            markSrc(inst.Src[0], swzLanes(inst.Src[0], compMask));
            slice.Insts.push_back(inst);
            continue;
        }
        uint8_t usedMask = 0U;
        if (inst.Dst < 0x10U) {
            if (inst.Dst != targetOutReg) continue;
            usedMask = liveTarget & inst.WriteMask;
            if (usedMask == 0U) continue;
            liveTarget &= static_cast<uint8_t>(~inst.WriteMask);
        } else {
            const uint8_t t = static_cast<uint8_t>((inst.Dst - 0x10U) & 0xFU);
            usedMask = liveTemp[t] & inst.WriteMask;
            if (usedMask == 0U) continue;
            liveTemp[t] &= static_cast<uint8_t>(~inst.WriteMask);
        }
        switch (inst.Op) {
        case DecodedOp::Dp4:
            markSrc(inst.Src[0], swzLanes(inst.Src[0], 0xFU));
            markSrc(inst.Src[1], swzLanes(inst.Src[1], 0xFU));
            break;
        case DecodedOp::Dp3:
            markSrc(inst.Src[0], swzLanes(inst.Src[0], 0xEU));
            markSrc(inst.Src[1], swzLanes(inst.Src[1], 0xEU));
            break;
        case DecodedOp::Dph:
            markSrc(inst.Src[0], swzLanes(inst.Src[0], 0xEU));
            markSrc(inst.Src[1], swzLanes(inst.Src[1], 0xFU));
            break;
        case DecodedOp::Dst:
            markSrc(inst.Src[0], swzLanes(inst.Src[0], static_cast<uint8_t>(usedMask & 0x6U)));
            markSrc(inst.Src[1], swzLanes(inst.Src[1], static_cast<uint8_t>(usedMask & 0x5U)));
            break;
        case DecodedOp::Ex2:
        case DecodedOp::Lg2:
        case DecodedOp::Rcp:
        case DecodedOp::Rsq:
            markSrc(inst.Src[0], swzLanes(inst.Src[0], 0x8U));
            break;
        case DecodedOp::Mad:
            markSrc(inst.Src[0], swzLanes(inst.Src[0], usedMask));
            markSrc(inst.Src[1], swzLanes(inst.Src[1], usedMask));
            markSrc(inst.Src[2], swzLanes(inst.Src[2], usedMask));
            break;
        case DecodedOp::MovFast:
        case DecodedOp::Mov:
        case DecodedOp::Flr:
            markSrc(inst.Src[0], swzLanes(inst.Src[0], usedMask));
            break;
        default: // Mul, Add, Max, Min, Sge, Slt
            markSrc(inst.Src[0], swzLanes(inst.Src[0], usedMask));
            markSrc(inst.Src[1], swzLanes(inst.Src[1], usedMask));
            break;
        }
        slice.Insts.push_back(inst);
    }
    std::reverse(slice.Insts.begin(), slice.Insts.end());
    DecodedInst endInst{};
    endInst.Op = DecodedOp::End;
    slice.Insts.push_back(endInst);
    uint16_t sliceOutZeroMask = 0xFFFFU;
    ComputeZeroMasks(slice.Insts, slice.TempZeroMask, sliceOutZeroMask);
    slice.NeedsTargetZero = ((sliceOutZeroMask >> targetOutReg) & 1U) != 0U;
}

[[nodiscard]] inline const OutputSlice& GetOutputSlice(FlatVariant& variant, uint8_t targetOutReg) {
    auto& mruSlice = variant.Slices[variant.SliceMru];
    if (mruSlice.Valid && mruSlice.OutputReg == targetOutReg) [[likely]] {
        return mruSlice;
    }
    for (size_t i = 0; i < variant.Slices.size(); ++i) {
        if (i == variant.SliceMru) continue;
        if (variant.Slices[i].Valid && variant.Slices[i].OutputReg == targetOutReg) {
            variant.SliceMru = static_cast<uint8_t>(i);
            return variant.Slices[i];
        }
    }
    const uint8_t slot = variant.SliceNext;
    variant.SliceNext = static_cast<uint8_t>((slot + 1U) % variant.Slices.size());
    BuildOutputSlice(variant, targetOutReg, variant.Slices[slot]);
    variant.SliceMru = slot;
    return variant.Slices[slot];
}

struct DecodedProgramCache {
    static constexpr size_t kCacheSize = 16U;
    std::array<DecodedProgram, kCacheSize> Entries{};
    size_t Mru = 0U;
    size_t NextSlot = 0U;
};

[[nodiscard]] inline DecodedProgram& GetDecodedProgram(std::span<const uint32_t> code,
                                                       std::span<const uint32_t> swizzles,
                                                       uint64_t programIdentity = 0U,
                                                       uint64_t swizzleIdentity = 0U) {
    thread_local std::unique_ptr<DecodedProgramCache> cachePtr;
    if (cachePtr == nullptr) [[unlikely]] {
        cachePtr = std::make_unique<DecodedProgramCache>();
    }
    auto& cache = cachePtr->Entries;
    auto& mru = cachePtr->Mru;
    auto& nextSlot = cachePtr->NextSlot;
    constexpr size_t kCacheSize = DecodedProgramCache::kCacheSize;

    const size_t codeBytes = code.size_bytes();
    const size_t swzBytes = swizzles.size_bytes();
    const bool hasIdentity = programIdentity != 0U && (swzBytes == 0U || swizzleIdentity != 0U);
    if (hasIdentity) {
        const auto matchesId = [&](const DecodedProgram& entry) noexcept {
            return entry.ProgramIdentity == programIdentity &&
                   entry.CodeWords.size() == code.size() &&
                   entry.SwizzleWords.size() == swizzles.size() &&
                   (swzBytes == 0U || entry.SwizzleIdentity == swizzleIdentity);
        };
        if (matchesId(cache[mru])) [[likely]] {
            return cache[mru];
        }
        for (size_t i = 0; i < kCacheSize; ++i) {
            if (i == mru) continue;
            if (matchesId(cache[i])) {
                mru = i;
                return cache[i];
            }
        }
    }

    const auto matches = [&](const DecodedProgram& entry) noexcept {
        return entry.CodeWords.size() == code.size() && entry.SwizzleWords.size() == swizzles.size() &&
               std::memcmp(entry.CodeWords.data(), code.data(), codeBytes) == 0 &&
               (swzBytes == 0U || std::memcmp(entry.SwizzleWords.data(), swizzles.data(), swzBytes) == 0);
    };
    const uint64_t storedProgId = hasIdentity ? programIdentity : 0U;
    const uint64_t storedSwzId = (hasIdentity && swzBytes != 0U) ? swizzleIdentity : 0U;

    if (matches(cache[mru])) [[likely]] {
        if (hasIdentity) {
            cache[mru].ProgramIdentity = storedProgId;
            cache[mru].SwizzleIdentity = storedSwzId;
        }
        return cache[mru];
    }

    const uint64_t quickKey = (static_cast<uint64_t>(code.size()) << 32U) ^
                              (static_cast<uint64_t>(swizzles.size()) << 48U) ^
                              code.front() ^ (static_cast<uint64_t>(code.back()) << 16U) ^
                              (swizzles.empty() ? 0ULL : (static_cast<uint64_t>(swizzles.front()) << 7U));
    for (size_t i = 0; i < kCacheSize; ++i) {
        if (i == mru) continue;
        if (cache[i].QuickKey == quickKey && matches(cache[i])) {
            if (hasIdentity) {
                cache[i].ProgramIdentity = storedProgId;
                cache[i].SwizzleIdentity = storedSwzId;
            }
            mru = i;
            return cache[i];
        }
    }

    const size_t slot = nextSlot;
    nextSlot = (nextSlot + 1U) % kCacheSize;
    DecodeProgramInto(code, swizzles, quickKey, storedProgId, storedSwzId, cache[slot]);
    mru = slot;
    return cache[slot];
}

[[nodiscard]] inline bool EvalCompareOp(uint8_t op, float a, float b) noexcept {
    switch (op) {
    case 0: return a == b;
    case 1: return a != b;
    case 2: return a < b;
    case 3: return a <= b;
    case 4: return a > b;
    case 5: return a >= b;
    default: return true;
    }
}

[[nodiscard]] inline bool EvalCondition(uint8_t condPacked, const std::array<bool, 2>& cmp) noexcept {
    const bool x = cmp[0] == (((condPacked >> 2U) & 1U) != 0U);
    const bool y = cmp[1] == (((condPacked >> 3U) & 1U) != 0U);
    switch (condPacked & 3U) {
    case 0: return x || y;
    case 1: return x && y;
    case 2: return x;
    default: return y;
    }
}

inline void StoreVector(Vector& dest, uint8_t mask, const Vector& value) noexcept {
    if (mask == 0xFU) [[likely]] {
        dest = value;
        return;
    }
    if ((mask & 0x8U) != 0U) dest[0] = value[0];
    if ((mask & 0x4U) != 0U) dest[1] = value[1];
    if ((mask & 0x2U) != 0U) dest[2] = value[2];
    if ((mask & 0x1U) != 0U) dest[3] = value[3];
}

inline void StoreScalar(Vector& dest, uint8_t mask, float value) noexcept {
    if (mask == 0xFU) {
        dest = {value, value, value, value};
        return;
    }
    if ((mask & 0x8U) != 0U) dest[0] = value;
    if ((mask & 0x4U) != 0U) dest[1] = value;
    if ((mask & 0x2U) != 0U) dest[2] = value;
    if ((mask & 0x1U) != 0U) dest[3] = value;
}

inline void StoreScalarFast(Vector& dest, uint8_t lane, uint8_t mask, float value) noexcept {
    if (lane < 4U) [[likely]] {
        dest[lane] = value;
        return;
    }
    StoreScalar(dest, mask, value);
}

template <bool WithReads>
struct FastContext {
    const std::array<Vector, 16>& Inputs;
    const std::array<Vector, 96>& FloatUniforms;
    const std::array<std::array<uint8_t, 4>, 4>& IntegerUniforms;
    const std::array<bool, 16>& BooleanUniforms;
    std::array<Vector, 16>& Outputs;
    std::array<Vector, 16> Temps;
    std::array<int32_t, 3> Address{};
    std::array<bool, 2> Compare{};
    uint64_t Read0 = 0;
    uint64_t Read1 = 0;

    [[nodiscard]] static constexpr uint16_t TempMaskFromCount(uint8_t count) noexcept {
        return count >= 16U ? uint16_t{0xFFFFU} : static_cast<uint16_t>((1U << count) - 1U);
    }

    FastContext(const std::array<Vector, 16>& in, const std::array<Vector, 96>& floats,
                const std::array<std::array<uint8_t, 4>, 4>& ints, const std::array<bool, 16>& bools,
                std::array<Vector, 16>& outs, uint16_t tempZeroMask) noexcept
        : Inputs(in), FloatUniforms(floats), IntegerUniforms(ints), BooleanUniforms(bools), Outputs(outs) {
        for (uint16_t m = tempZeroMask; m != 0U; m &= static_cast<uint16_t>(m - 1U)) {
            Temps[static_cast<size_t>(std::countr_zero(m))] = {};
        }
    }

    [[nodiscard]] Vector& Dest(uint8_t dst) noexcept {
        return dst < 0x10U ? Outputs[dst] : Temps[(dst - 0x10U) & 0xFU];
    }

    [[nodiscard]] const Vector& RegisterRef(const DecodedOperand& op) noexcept {
        if (op.Reg < 0x10U) return Inputs[op.Reg];
        if (op.Reg < 0x20U) return Temps[op.Reg - 0x10U];
        uint32_t idx = static_cast<uint32_t>(op.Reg - 0x20U);
        if (op.AddrReg != 0U) {
            int32_t offset = Address[op.AddrReg - 1U];
            if (offset < -128 || offset > 127) [[unlikely]] offset = 0;
            idx = static_cast<uint32_t>((static_cast<int32_t>(idx) + offset) & 0x7F);
            if (idx >= 96U) [[unlikely]] return kOnesVector;
        }
        if constexpr (WithReads) {
            const uint64_t bit = uint64_t{1} << (idx & 63U);
            if (idx < 64U) Read0 |= bit;
            else Read1 |= bit;
        }
        return FloatUniforms[idx];
    }

    [[nodiscard]] const Vector& OperandRef(const DecodedOperand& op, Vector& scratch) noexcept {
        const Vector& raw = RegisterRef(op);
        if (op.IdentityPos != 0U) [[likely]] return raw;
        const float c0 = raw[op.Swz[0]];
        const float c1 = raw[op.Swz[1]];
        const float c2 = raw[op.Swz[2]];
        const float c3 = raw[op.Swz[3]];
        if (op.Negate == 0U) [[likely]] {
            scratch = {c0, c1, c2, c3};
        } else {
            scratch = {-c0, -c1, -c2, -c3};
        }
        return scratch;
    }

    [[nodiscard]] float OperandComp0(const DecodedOperand& op) noexcept {
        const Vector& raw = RegisterRef(op);
        const float c0 = raw[op.Swz[0]];
        return op.Negate != 0U ? -c0 : c0;
    }

    // Executes any non-control-flow instruction (plus End -> 0); returns 1 on
    // normal completion, 0 on End, -1 on Invalid/control-flow. Compact form
    // sharing binary operand loads and vector/scalar store tails so compilers
    // inline it directly into RunStraightLine and RunGeneral.
#if defined(__GNUC__) || defined(__clang__)
    __attribute__((always_inline))
#endif
    [[nodiscard]] inline int ExecDataOpInline(const DecodedInst& inst) noexcept {
        Vector sa, sb, sc, r;
        float scalar;
        if (inst.Op <= DecodedOp::Dst) {
            const Vector& a = OperandRef(inst.Src[0], sa);
            const Vector& b = OperandRef(inst.Src[1], sb);
            switch (inst.Op) {
            case DecodedOp::Dp4:
                scalar = ((a[0] * b[0] + a[1] * b[1]) + a[2] * b[2]) + a[3] * b[3];
                if (std::isnan(scalar)) [[unlikely]] scalar = Dp4Slow(a, b);
                goto store_scalar;
            case DecodedOp::Dp3:
                scalar = (a[0] * b[0] + a[1] * b[1]) + a[2] * b[2];
                if (std::isnan(scalar)) [[unlikely]] scalar = Dp3Slow(a, b);
                goto store_scalar;
            case DecodedOp::Dph:
                scalar = ((a[0] * b[0] + a[1] * b[1]) + a[2] * b[2]) + b[3];
                if (std::isnan(scalar)) [[unlikely]] scalar = DphSlow(a, b);
                goto store_scalar;
            case DecodedOp::Mul:
                r = {a[0] * b[0], a[1] * b[1], a[2] * b[2], a[3] * b[3]};
                if (!((r[0] == r[0]) & (r[1] == r[1]) & (r[2] == r[2]) & (r[3] == r[3]))) [[unlikely]] {
                    r = MulSlow(a, b);
                }
                goto store_vec;
            case DecodedOp::Add:
                r = {a[0] + b[0], a[1] + b[1], a[2] + b[2], a[3] + b[3]};
                goto store_vec;
            case DecodedOp::Max:
                // Exactly these forms: max(0, NaN) = NaN and max(NaN, 0) = 0 on the PICA.
                r = {a[0] > b[0] ? a[0] : b[0], a[1] > b[1] ? a[1] : b[1],
                     a[2] > b[2] ? a[2] : b[2], a[3] > b[3] ? a[3] : b[3]};
                goto store_vec;
            case DecodedOp::Min:
                r = {a[0] < b[0] ? a[0] : b[0], a[1] < b[1] ? a[1] : b[1],
                     a[2] < b[2] ? a[2] : b[2], a[3] < b[3] ? a[3] : b[3]};
                goto store_vec;
            case DecodedOp::Sge:
                r = {a[0] >= b[0] ? 1.0F : 0.0F, a[1] >= b[1] ? 1.0F : 0.0F,
                     a[2] >= b[2] ? 1.0F : 0.0F, a[3] >= b[3] ? 1.0F : 0.0F};
                goto store_vec;
            case DecodedOp::Slt:
                r = {a[0] < b[0] ? 1.0F : 0.0F, a[1] < b[1] ? 1.0F : 0.0F,
                     a[2] < b[2] ? 1.0F : 0.0F, a[3] < b[3] ? 1.0F : 0.0F};
                goto store_vec;
            default: // DecodedOp::Dst
                r = {1.0F, Multiply(a[1], b[1]), a[2], b[3]};
                goto store_vec;
            }
        }
        switch (inst.Op) {
        case DecodedOp::Mad: {
            const Vector& a = OperandRef(inst.Src[0], sa);
            const Vector& b = OperandRef(inst.Src[1], sb);
            const Vector& c = OperandRef(inst.Src[2], sc);
            r = {a[0] * b[0] + c[0], a[1] * b[1] + c[1], a[2] * b[2] + c[2], a[3] * b[3] + c[3]};
            if (!((r[0] == r[0]) & (r[1] == r[1]) & (r[2] == r[2]) & (r[3] == r[3]))) [[unlikely]] {
                r = MadSlow(a, b, c);
            }
            goto store_vec;
        }
        case DecodedOp::MovFast:
            Dest(inst.Dst) = RegisterRef(inst.Src[0]);
            return 1;
        case DecodedOp::Mov:
            StoreVector(Dest(inst.Dst), inst.WriteMask, OperandRef(inst.Src[0], sa));
            return 1;
        case DecodedOp::Mova: {
            const Vector& raw = RegisterRef(inst.Src[0]);
            if ((inst.WriteMask & 0x8U) != 0U) {
                const float v0 = raw[inst.Src[0].Swz[0]];
                Address[0] = static_cast<int32_t>(inst.Src[0].Negate != 0U ? -v0 : v0);
            }
            if ((inst.WriteMask & 0x4U) != 0U) {
                const float v1 = raw[inst.Src[0].Swz[1]];
                Address[1] = static_cast<int32_t>(inst.Src[0].Negate != 0U ? -v1 : v1);
            }
            return 1;
        }
        case DecodedOp::Flr: {
            const Vector& a = OperandRef(inst.Src[0], sa);
            r = {std::floor(a[0]), std::floor(a[1]), std::floor(a[2]), std::floor(a[3])};
            goto store_vec;
        }
        case DecodedOp::Ex2:
            scalar = std::exp2(OperandComp0(inst.Src[0]));
            goto store_scalar;
        case DecodedOp::Lg2:
            scalar = std::log2(OperandComp0(inst.Src[0]));
            goto store_scalar;
        case DecodedOp::Rcp:
            scalar = 1.0F / OperandComp0(inst.Src[0]);
            goto store_scalar;
        case DecodedOp::Rsq:
            scalar = 1.0F / std::sqrt(OperandComp0(inst.Src[0]));
            goto store_scalar;
        case DecodedOp::Cmp: {
            const Vector& rawA = RegisterRef(inst.Src[0]);
            const Vector& rawB = RegisterRef(inst.Src[1]);
            float a0 = rawA[inst.Src[0].Swz[0]];
            float a1 = rawA[inst.Src[0].Swz[1]];
            if (inst.Src[0].Negate != 0U) {
                a0 = -a0;
                a1 = -a1;
            }
            float b0 = rawB[inst.Src[1].Swz[0]];
            float b1 = rawB[inst.Src[1].Swz[1]];
            if (inst.Src[1].Negate != 0U) {
                b0 = -b0;
                b1 = -b1;
            }
            Compare[0] = EvalCompareOp(inst.Dst, a0, b0);
            Compare[1] = EvalCompareOp(inst.WriteMask, a1, b1);
            return 1;
        }
        case DecodedOp::Nop:
            return 1;
        case DecodedOp::End:
            return 0;
        default:
            return -1;
        }
    store_vec:
        StoreVector(Dest(inst.Dst), inst.WriteMask, r);
        return 1;
    store_scalar:
        StoreScalarFast(Dest(inst.Dst), inst.UniformId, inst.WriteMask, scalar);
        return 1;
    }

    [[nodiscard]] bool ExecDataOp(const DecodedInst& inst) noexcept {
        return ExecDataOpInline(inst) > 0;
    }

    [[nodiscard]] bool RunStraightLineSlice(const DecodedInst* insts, size_t count) noexcept {
        const DecodedInst* ip = insts;
        const DecodedInst* const endIp = insts + count;
        for (; ip < endIp; ++ip) {
            const int status = ExecDataOpInline(*ip);
            if (status <= 0) [[unlikely]] return status == 0;
        }
        return false;
    }

    [[nodiscard]] bool RunStraightLine(const DecodedProgram& prog, uint32_t entryPoint) noexcept {
        if (entryPoint >= prog.Insts.size()) return false;
        const size_t limit = std::min<size_t>(prog.Insts.size(),
                                              static_cast<size_t>(entryPoint) + kMaximumSteps);
        return RunStraightLineSlice(prog.Insts.data() + entryPoint, limit - entryPoint);
    }

    [[nodiscard]] bool RunGeneral(const DecodedProgram& prog, uint32_t entryPoint) noexcept {
        RingStack<CallEntry, 4> calls;
        RingStack<IfEntry, 8> ifs;
        RingStack<LoopEntry, 4> loops;
        uint8_t activeScopes = 0U; // bit 0: calls, bit 1: ifs, bit 2: loops
        const DecodedInst* const base = prog.Insts.data();
        const uint32_t codeSize = static_cast<uint32_t>(prog.Insts.size());
        uint32_t pc = entryPoint;

        for (uint32_t step = 0; step < kMaximumSteps; ++step) {
            if (pc >= codeSize) [[unlikely]] return false;
            const DecodedInst& inst = base[pc];
            const uint32_t next = pc + 1U;
            if (inst.Op <= DecodedOp::Nop) [[likely]] {
                (void)ExecDataOpInline(inst);
                if (activeScopes == 0U) {
                    pc = next;
                    continue;
                }
                pc = next;
                if ((activeScopes & 1U) != 0U && calls.Top().EndAddress == next) {
                    uint32_t callPc = next;
                    for (unsigned popped = 0; popped < 4U; ++popped) {
                        if (calls.Empty() || calls.Top().EndAddress != callPc) break;
                        if (popped < 3U) {
                            pc = calls.Top().ReturnAddress;
                            callPc = pc;
                        }
                        calls.Pop();
                    }
                    if (calls.Empty()) activeScopes &= ~1U;
                }
                if ((activeScopes & 2U) != 0U && ifs.Top().ElseAddress == next) {
                    pc = ifs.Top().EndAddress;
                    ifs.Pop();
                    if (ifs.Empty()) activeScopes &= ~2U;
                }
                if ((activeScopes & 4U) != 0U && loops.Top().EndAddress == next) {
                    auto& loop = loops.Top();
                    Address[2] += loop.Increment;
                    if (loop.Remaining-- != 0U) {
                        pc = loop.EntryAddress;
                    } else {
                        pc = loop.EndAddress;
                        if (loops.Size() > 1U) Address[2] = loop.PreviousCounter;
                        loops.Pop();
                        if (loops.Empty()) activeScopes &= ~4U;
                    }
                }
                continue;
            }
            if (inst.Op == DecodedOp::End) return true;

            uint32_t target = next;
            bool breakLoop = false;
            switch (inst.Op) {
            case DecodedOp::Break:
                breakLoop = true;
                break;
            case DecodedOp::Breakc:
                breakLoop = EvalCondition(inst.WriteMask, Compare);
                break;
            case DecodedOp::Call:
                calls.Push({inst.EndOrCount, next});
                activeScopes |= 1U;
                target = inst.Target;
                break;
            case DecodedOp::Callc:
                if (EvalCondition(inst.WriteMask, Compare)) {
                    calls.Push({inst.EndOrCount, next});
                    activeScopes |= 1U;
                    target = inst.Target;
                }
                break;
            case DecodedOp::Callu:
                if (BooleanUniforms[inst.UniformId]) {
                    calls.Push({inst.EndOrCount, next});
                    activeScopes |= 1U;
                    target = inst.Target;
                }
                break;
            case DecodedOp::Ifu:
                if (BooleanUniforms[inst.UniformId]) {
                    ifs.Push({inst.Target, inst.EndOrCount});
                    activeScopes |= 2U;
                } else {
                    target = inst.Target;
                }
                break;
            case DecodedOp::Ifc:
                if (EvalCondition(inst.WriteMask, Compare)) {
                    ifs.Push({inst.Target, inst.EndOrCount});
                    activeScopes |= 2U;
                } else {
                    target = inst.Target;
                }
                break;
            case DecodedOp::Loop: {
                const auto& parameters = IntegerUniforms[inst.UniformId];
                loops.Push({next, inst.EndOrCount, parameters[0], parameters[2],
                            static_cast<uint8_t>(Address[2])});
                activeScopes |= 4U;
                Address[2] = parameters[1];
                break;
            }
            case DecodedOp::Jmpc:
                if (EvalCondition(inst.WriteMask, Compare)) target = inst.Target;
                break;
            case DecodedOp::Jmpu:
                if (BooleanUniforms[inst.UniformId] == (inst.WriteMask != 0U)) target = inst.Target;
                break;
            default:
                return false;
            }

            if (breakLoop && (activeScopes & 4U) == 0U) {
                return false;
            }

            pc = target;
            if (activeScopes != 0U) {
                if ((activeScopes & 1U) != 0U && calls.Top().EndAddress == next) {
                    uint32_t callPc = next;
                    for (unsigned popped = 0; popped < 4U; ++popped) {
                        if (calls.Empty() || calls.Top().EndAddress != callPc) break;
                        if (popped < 3U) {
                            pc = calls.Top().ReturnAddress;
                            callPc = pc;
                        }
                        calls.Pop();
                    }
                    if (calls.Empty()) activeScopes &= ~1U;
                }
                if ((activeScopes & 2U) != 0U && ifs.Top().ElseAddress == next) {
                    pc = ifs.Top().EndAddress;
                    ifs.Pop();
                    if (ifs.Empty()) activeScopes &= ~2U;
                }
                if ((activeScopes & 4U) != 0U && (loops.Top().EndAddress == next || breakLoop)) {
                    auto& loop = loops.Top();
                    Address[2] += loop.Increment;
                    if (!breakLoop && loop.Remaining-- != 0U) {
                        pc = loop.EntryAddress;
                    } else {
                        pc = loop.EndAddress;
                        if (loops.Size() > 1U) Address[2] = loop.PreviousCounter;
                        loops.Pop();
                        if (loops.Empty()) activeScopes &= ~4U;
                    }
                }
            }
        }
        return false;
    }
};

// Cold-path evaluator with row-taint tracking (kept out of line so plain
// evaluations do not allocate TaintState on their stack frame).
#if defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
inline bool EvaluateWithTaint(const PicaVertexProgramCpuInput& input, const DecodedProgram& prog,
                              const std::array<Vector, 16>& inputs, PicaVertexProgramCpuResult& result) noexcept {
    PicaVertexProgramCpuTaint& outTaint = *input.Taint;
    outTaint = {};
    std::array<RowVector, 16> tempRows;
    for (uint8_t t = 0; t < prog.TempInitCount; ++t) tempRows[t] = {};
    std::array<Rows, 3> addrRows{};
    std::array<Rows, 2> cmpRows{};
    Rows controlRows{};

    FastContext<true> ctx(inputs, *input.FloatUniforms, *input.IntegerUniforms, *input.BooleanUniforms,
                          result.Outputs, FastContext<true>::TempMaskFromCount(prog.TempInitCount));

    const auto sourceRows = [&](const DecodedOperand& op) noexcept -> RowVector {
        if (op.Reg < 0x10U) return {};
        if (op.Reg < 0x20U) {
            const RowVector& tr = tempRows[op.Reg - 0x10U];
            return {tr[op.Swz[0]], tr[op.Swz[1]], tr[op.Swz[2]], tr[op.Swz[3]]};
        }
        Rows rows = op.AddrReg != 0U ? addrRows[op.AddrReg - 1U] : Rows{};
        int32_t index = static_cast<int32_t>(op.Reg - 0x20U);
        if (op.AddrReg != 0U) {
            int32_t offset = ctx.Address[op.AddrReg - 1U];
            if (offset < -128 || offset > 127) offset = 0;
            index = (index + offset) & 0x7F;
        }
        if (index < 96) {
            rows[static_cast<size_t>(index) >> 6U] |= uint64_t{1} << (static_cast<size_t>(index) & 63U);
        }
        return {rows, rows, rows, rows};
    };

    const auto storeRows = [&](uint8_t dst, uint8_t mask, const RowVector& rows) noexcept {
        RowVector& destination = dst < 0x10U ? outTaint.Outputs[dst] : tempRows[(dst - 0x10U) & 0xFU];
        for (unsigned c = 0; c < 4U; ++c) {
            if ((mask & (0x8U >> c)) == 0U) continue;
            destination[c] = Union(rows[c], controlRows);
            outTaint.Read = Union(outTaint.Read, rows[c]);
        }
    };

    const auto conditionUsed = [&]() noexcept {
        const Rows rows = Union(cmpRows[0], cmpRows[1]);
        controlRows = Union(controlRows, rows);
        outTaint.Discrete = Union(outTaint.Discrete, rows);
    };

    RingStack<CallEntry, 4> calls;
    RingStack<IfEntry, 8> ifs;
    RingStack<LoopEntry, 4> loops;
    uint8_t activeScopes = 0U;
    const DecodedInst* const base = prog.Insts.data();
    const uint32_t codeSize = static_cast<uint32_t>(prog.Insts.size());
    uint32_t pc = input.EntryPoint;
    bool completed = false;

    for (uint32_t step = 0; step < kMaximumSteps; ++step) {
        if (pc >= codeSize) break;
        const DecodedInst& inst = base[pc];
        if (inst.Op == DecodedOp::End) {
            completed = true;
            break;
        }
        const uint32_t next = pc + 1U;
        uint32_t target = next;
        bool breakLoop = false;

        if (inst.Op == DecodedOp::Mova) {
            // Compute sourceRows BEFORE ctx.ExecDataOp mutates ctx.Address!
            const RowVector ra = sourceRows(inst.Src[0]);
            (void)ctx.ExecDataOp(inst);
            for (unsigned i = 0; i < 2U; ++i) {
                if ((inst.WriteMask & (0x8U >> i)) == 0U) continue;
                addrRows[i] = Union(ra[i], controlRows);
                outTaint.Discrete = Union(outTaint.Discrete, addrRows[i]);
                outTaint.Read = Union(outTaint.Read, ra[i]);
            }
        } else if (inst.Op == DecodedOp::Cmp) {
            (void)ctx.ExecDataOp(inst);
            const RowVector ra = sourceRows(inst.Src[0]);
            const RowVector rb = sourceRows(inst.Src[1]);
            for (unsigned i = 0; i < 2U; ++i) {
                cmpRows[i] = Union(ra[i], rb[i]);
                outTaint.Read = Union(outTaint.Read, cmpRows[i]);
            }
        } else if (inst.Op == DecodedOp::Mad) {
            (void)ctx.ExecDataOp(inst);
            const RowVector ra = sourceRows(inst.Src[0]);
            const RowVector rb = sourceRows(inst.Src[1]);
            const RowVector rc = sourceRows(inst.Src[2]);
            RowVector rows{};
            for (unsigned i = 0; i < 4U; ++i) rows[i] = Union(Union(ra[i], rb[i]), rc[i]);
            storeRows(inst.Dst, inst.WriteMask, rows);
        } else if (inst.Op <= DecodedOp::Nop) {
            if (!ctx.ExecDataOp(inst)) break;
            if (inst.Op != DecodedOp::Nop) {
                const RowVector ra = sourceRows(inst.Src[0]);
                RowVector rows{};
                const auto mergeAll = [&](unsigned countA, bool withB, unsigned countB) {
                    Rows merged{};
                    for (unsigned i = 0; i < countA; ++i) merged = Union(merged, ra[i]);
                    if (withB) {
                        const RowVector rb = sourceRows(inst.Src[1]);
                        for (unsigned i = 0; i < countB; ++i) merged = Union(merged, rb[i]);
                    }
                    rows.fill(merged);
                };
                switch (inst.Op) {
                case DecodedOp::Dp3: mergeAll(3U, true, 3U); break;
                case DecodedOp::Dp4: mergeAll(4U, true, 4U); break;
                case DecodedOp::Dph: mergeAll(3U, true, 4U); break;
                case DecodedOp::Dst: {
                    const RowVector rb = sourceRows(inst.Src[1]);
                    rows = {Rows{}, Union(ra[1], rb[1]), ra[2], rb[3]};
                    break;
                }
                case DecodedOp::Ex2:
                case DecodedOp::Lg2:
                case DecodedOp::Rcp:
                case DecodedOp::Rsq:
                    mergeAll(1U, false, 0U);
                    break;
                case DecodedOp::Mov:
                case DecodedOp::MovFast:
                    rows = ra;
                    break;
                case DecodedOp::Flr:
                    rows = ra;
                    break;
                default: {
                    const RowVector rb = sourceRows(inst.Src[1]);
                    for (unsigned i = 0; i < 4U; ++i) rows[i] = Union(ra[i], rb[i]);
                    break;
                }
                }
                storeRows(inst.Dst, inst.WriteMask, rows);
            }
        } else {
            switch (inst.Op) {
            case DecodedOp::Break:
                breakLoop = true;
                break;
            case DecodedOp::Breakc:
                breakLoop = EvalCondition(inst.WriteMask, ctx.Compare);
                conditionUsed();
                break;
            case DecodedOp::Call:
                calls.Push({inst.EndOrCount, next});
                activeScopes |= 1U;
                target = inst.Target;
                break;
            case DecodedOp::Callc:
                conditionUsed();
                if (EvalCondition(inst.WriteMask, ctx.Compare)) {
                    calls.Push({inst.EndOrCount, next});
                    activeScopes |= 1U;
                    target = inst.Target;
                }
                break;
            case DecodedOp::Callu:
                if (ctx.BooleanUniforms[inst.UniformId]) {
                    calls.Push({inst.EndOrCount, next});
                    activeScopes |= 1U;
                    target = inst.Target;
                }
                break;
            case DecodedOp::Ifu:
                if (ctx.BooleanUniforms[inst.UniformId]) {
                    ifs.Push({inst.Target, inst.EndOrCount});
                    activeScopes |= 2U;
                } else {
                    target = inst.Target;
                }
                break;
            case DecodedOp::Ifc:
                conditionUsed();
                if (EvalCondition(inst.WriteMask, ctx.Compare)) {
                    ifs.Push({inst.Target, inst.EndOrCount});
                    activeScopes |= 2U;
                } else {
                    target = inst.Target;
                }
                break;
            case DecodedOp::Loop: {
                const auto& parameters = ctx.IntegerUniforms[inst.UniformId];
                loops.Push({next, inst.EndOrCount, parameters[0], parameters[2],
                            static_cast<uint8_t>(ctx.Address[2])});
                activeScopes |= 4U;
                ctx.Address[2] = parameters[1];
                break;
            }
            case DecodedOp::Jmpc:
                conditionUsed();
                if (EvalCondition(inst.WriteMask, ctx.Compare)) target = inst.Target;
                break;
            case DecodedOp::Jmpu:
                if (ctx.BooleanUniforms[inst.UniformId] == (inst.WriteMask != 0U)) target = inst.Target;
                break;
            default:
                if (input.FloatUniformReads != nullptr) {
                    (*input.FloatUniformReads)[0] |= ctx.Read0;
                    (*input.FloatUniformReads)[1] |= ctx.Read1;
                }
                return false;
            }
        }

        if (breakLoop && (activeScopes & 4U) == 0U) {
            break;
        }

        pc = target;
        if (activeScopes != 0U) {
            if ((activeScopes & 1U) != 0U && calls.Top().EndAddress == next) {
                uint32_t callPc = next;
                for (unsigned popped = 0; popped < 4U; ++popped) {
                    if (calls.Empty() || calls.Top().EndAddress != callPc) break;
                    if (popped < 3U) {
                        pc = calls.Top().ReturnAddress;
                        callPc = pc;
                    }
                    calls.Pop();
                }
                if (calls.Empty()) activeScopes &= ~1U;
            }
            if ((activeScopes & 2U) != 0U && ifs.Top().ElseAddress == next) {
                pc = ifs.Top().EndAddress;
                ifs.Pop();
                if (ifs.Empty()) activeScopes &= ~2U;
            }
            if ((activeScopes & 4U) != 0U && (loops.Top().EndAddress == next || breakLoop)) {
                auto& loop = loops.Top();
                ctx.Address[2] += loop.Increment;
                if (!breakLoop && loop.Remaining-- != 0U) {
                    pc = loop.EntryAddress;
                } else {
                    pc = loop.EndAddress;
                    if (loops.Size() > 1U) ctx.Address[2] = loop.PreviousCounter;
                    loops.Pop();
                    if (loops.Empty()) activeScopes &= ~4U;
                }
            }
        }
    }

    if (input.FloatUniformReads != nullptr) {
        (*input.FloatUniformReads)[0] |= ctx.Read0;
        (*input.FloatUniformReads)[1] |= ctx.Read1;
    }
    return completed;
}

inline void BuildStaticTaint(FlatVariant& variant) {
    if (variant.StaticTaint == nullptr) {
        variant.StaticTaint = std::make_unique<PicaVertexProgramCpuTaint>();
    }
    PicaVertexProgramCpuTaint& outTaint = *variant.StaticTaint;
    outTaint = {};
    Rows staticReadMask{};
    std::array<RowVector, 16> tempRows{};

    const auto noteRead = [&](const DecodedOperand& op) noexcept {
        if (op.Reg >= 0x20U) {
            const uint32_t idx = static_cast<uint32_t>(op.Reg - 0x20U) & 0x7FU;
            if (idx < 96U) {
                staticReadMask[idx >> 6U] |= uint64_t{1} << (idx & 63U);
            }
        }
    };

    const auto sourceRows = [&](const DecodedOperand& op) noexcept -> RowVector {
        if (op.Reg < 0x10U) return {};
        if (op.Reg < 0x20U) {
            const RowVector& tr = tempRows[op.Reg - 0x10U];
            return {tr[op.Swz[0]], tr[op.Swz[1]], tr[op.Swz[2]], tr[op.Swz[3]]};
        }
        Rows rows{};
        const uint32_t idx = static_cast<uint32_t>(op.Reg - 0x20U) & 0x7FU;
        if (idx < 96U) {
            rows[idx >> 6U] |= uint64_t{1} << (idx & 63U);
        }
        return {rows, rows, rows, rows};
    };

    const auto storeRows = [&](uint8_t dst, uint8_t mask, const RowVector& rows) noexcept {
        RowVector& destination = dst < 0x10U ? outTaint.Outputs[dst] : tempRows[(dst - 0x10U) & 0xFU];
        for (unsigned c = 0; c < 4U; ++c) {
            if ((mask & (0x8U >> c)) == 0U) continue;
            destination[c] = rows[c];
            outTaint.Read = Union(outTaint.Read, rows[c]);
        }
    };

    for (const DecodedInst& inst : variant.Insts) {
        if (inst.Op == DecodedOp::End) break;
        if (inst.Op == DecodedOp::Nop) continue;
        const unsigned srcCount = DataOpSourceCount(inst.Op);
        for (unsigned s = 0; s < srcCount; ++s) {
            noteRead(inst.Src[s]);
        }
        if (inst.Op == DecodedOp::Cmp) {
            const RowVector ra = sourceRows(inst.Src[0]);
            const RowVector rb = sourceRows(inst.Src[1]);
            for (unsigned i = 0; i < 2U; ++i) {
                outTaint.Read = Union(outTaint.Read, Union(ra[i], rb[i]));
            }
        } else if (inst.Op == DecodedOp::Mad) {
            const RowVector ra = sourceRows(inst.Src[0]);
            const RowVector rb = sourceRows(inst.Src[1]);
            const RowVector rc = sourceRows(inst.Src[2]);
            RowVector rows{};
            for (unsigned i = 0; i < 4U; ++i) rows[i] = Union(Union(ra[i], rb[i]), rc[i]);
            storeRows(inst.Dst, inst.WriteMask, rows);
        } else {
            const RowVector ra = sourceRows(inst.Src[0]);
            RowVector rows{};
            const auto mergeAll = [&](unsigned countA, bool withB, unsigned countB) {
                Rows merged{};
                for (unsigned i = 0; i < countA; ++i) merged = Union(merged, ra[i]);
                if (withB) {
                    const RowVector rb = sourceRows(inst.Src[1]);
                    for (unsigned i = 0; i < countB; ++i) merged = Union(merged, rb[i]);
                }
                rows.fill(merged);
            };
            switch (inst.Op) {
            case DecodedOp::Dp3: mergeAll(3U, true, 3U); break;
            case DecodedOp::Dp4: mergeAll(4U, true, 4U); break;
            case DecodedOp::Dph: mergeAll(3U, true, 4U); break;
            case DecodedOp::Dst: {
                const RowVector rb = sourceRows(inst.Src[1]);
                rows = {Rows{}, Union(ra[1], rb[1]), ra[2], rb[3]};
                break;
            }
            case DecodedOp::Ex2:
            case DecodedOp::Lg2:
            case DecodedOp::Rcp:
            case DecodedOp::Rsq:
                mergeAll(1U, false, 0U);
                break;
            case DecodedOp::Mov:
            case DecodedOp::MovFast:
            case DecodedOp::Flr:
                rows = ra;
                break;
            default: {
                const RowVector rb = sourceRows(inst.Src[1]);
                for (unsigned i = 0; i < 4U; ++i) rows[i] = Union(ra[i], rb[i]);
                break;
            }
            }
            storeRows(inst.Dst, inst.WriteMask, rows);
        }
    }
    variant.StaticReadMask = staticReadMask;
    variant.StaticTaintReady = true;
}

#if defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
inline bool EvaluateWithTaintStraightLine(const PicaVertexProgramCpuInput& input, const DecodedProgram& prog,
                                          const FlatVariant& variant, const std::array<Vector, 16>& inputs,
                                          PicaVertexProgramCpuResult& result) noexcept {
    PicaVertexProgramCpuTaint& outTaint = *input.Taint;
    outTaint = {};
    std::array<RowVector, 16> tempRows;
    for (uint8_t t = 0; t < prog.TempInitCount; ++t) tempRows[t] = {};
    std::array<Rows, 3> addrRows{};

    FastContext<true> ctx(inputs, *input.FloatUniforms, *input.IntegerUniforms, *input.BooleanUniforms,
                          result.Outputs, variant.TempZeroMask);

    const auto sourceRows = [&](const DecodedOperand& op) noexcept -> RowVector {
        if (op.Reg < 0x10U) return {};
        if (op.Reg < 0x20U) {
            const RowVector& tr = tempRows[op.Reg - 0x10U];
            return {tr[op.Swz[0]], tr[op.Swz[1]], tr[op.Swz[2]], tr[op.Swz[3]]};
        }
        Rows rows = op.AddrReg != 0U ? addrRows[op.AddrReg - 1U] : Rows{};
        int32_t index = static_cast<int32_t>(op.Reg - 0x20U);
        if (op.AddrReg != 0U) {
            int32_t offset = ctx.Address[op.AddrReg - 1U];
            if (offset < -128 || offset > 127) offset = 0;
            index = (index + offset) & 0x7F;
        }
        if (index < 96) {
            rows[static_cast<size_t>(index) >> 6U] |= uint64_t{1} << (static_cast<size_t>(index) & 63U);
        }
        return {rows, rows, rows, rows};
    };

    const auto storeRows = [&](uint8_t dst, uint8_t mask, const RowVector& rows) noexcept {
        RowVector& destination = dst < 0x10U ? outTaint.Outputs[dst] : tempRows[(dst - 0x10U) & 0xFU];
        for (unsigned c = 0; c < 4U; ++c) {
            if ((mask & (0x8U >> c)) == 0U) continue;
            destination[c] = rows[c];
            outTaint.Read = Union(outTaint.Read, rows[c]);
        }
    };

    bool completed = false;
    for (const DecodedInst& inst : variant.Insts) {
        if (inst.Op == DecodedOp::End) {
            completed = true;
            break;
        }
        if (inst.Op == DecodedOp::Mova) {
            const RowVector ra = sourceRows(inst.Src[0]);
            (void)ctx.ExecDataOp(inst);
            for (unsigned i = 0; i < 2U; ++i) {
                if ((inst.WriteMask & (0x8U >> i)) == 0U) continue;
                addrRows[i] = ra[i];
                outTaint.Discrete = Union(outTaint.Discrete, addrRows[i]);
                outTaint.Read = Union(outTaint.Read, ra[i]);
            }
        } else if (inst.Op == DecodedOp::Cmp) {
            (void)ctx.ExecDataOp(inst);
            const RowVector ra = sourceRows(inst.Src[0]);
            const RowVector rb = sourceRows(inst.Src[1]);
            for (unsigned i = 0; i < 2U; ++i) {
                outTaint.Read = Union(outTaint.Read, Union(ra[i], rb[i]));
            }
        } else if (inst.Op == DecodedOp::Mad) {
            (void)ctx.ExecDataOp(inst);
            const RowVector ra = sourceRows(inst.Src[0]);
            const RowVector rb = sourceRows(inst.Src[1]);
            const RowVector rc = sourceRows(inst.Src[2]);
            RowVector rows{};
            for (unsigned i = 0; i < 4U; ++i) rows[i] = Union(Union(ra[i], rb[i]), rc[i]);
            storeRows(inst.Dst, inst.WriteMask, rows);
        } else if (inst.Op != DecodedOp::Nop) {
            if (!ctx.ExecDataOp(inst)) break;
            const RowVector ra = sourceRows(inst.Src[0]);
            RowVector rows{};
            const auto mergeAll = [&](unsigned countA, bool withB, unsigned countB) {
                Rows merged{};
                for (unsigned i = 0; i < countA; ++i) merged = Union(merged, ra[i]);
                if (withB) {
                    const RowVector rb = sourceRows(inst.Src[1]);
                    for (unsigned i = 0; i < countB; ++i) merged = Union(merged, rb[i]);
                }
                rows.fill(merged);
            };
            switch (inst.Op) {
            case DecodedOp::Dp3: mergeAll(3U, true, 3U); break;
            case DecodedOp::Dp4: mergeAll(4U, true, 4U); break;
            case DecodedOp::Dph: mergeAll(3U, true, 4U); break;
            case DecodedOp::Dst: {
                const RowVector rb = sourceRows(inst.Src[1]);
                rows = {Rows{}, Union(ra[1], rb[1]), ra[2], rb[3]};
                break;
            }
            case DecodedOp::Ex2:
            case DecodedOp::Lg2:
            case DecodedOp::Rcp:
            case DecodedOp::Rsq:
                mergeAll(1U, false, 0U);
                break;
            case DecodedOp::Mov:
            case DecodedOp::MovFast:
            case DecodedOp::Flr:
                rows = ra;
                break;
            default: {
                const RowVector rb = sourceRows(inst.Src[1]);
                for (unsigned i = 0; i < 4U; ++i) rows[i] = Union(ra[i], rb[i]);
                break;
            }
            }
            storeRows(inst.Dst, inst.WriteMask, rows);
        }
    }

    if (input.FloatUniformReads != nullptr) {
        (*input.FloatUniformReads)[0] |= ctx.Read0;
        (*input.FloatUniformReads)[1] |= ctx.Read1;
    }
    return completed;
}

} // namespace PicaVertexProgramCpuDetail

// Returns cached static row taint when the program's control flow flattens
// statically for (EntryPoint, BooleanUniforms) and contains no MOVA
// instructions, meaning the taint is independent of vertex inputs and float
// uniform values. Returns nullptr otherwise.
[[nodiscard]] inline const PicaVertexProgramCpuTaint* TryGetStaticPicaVertexProgramTaint(
    const PicaVertexProgramCpuInput& input) {
    if (input.BooleanUniforms == nullptr || input.Program.empty()) {
        return nullptr;
    }
    auto& prog = PicaVertexProgramCpuDetail::GetDecodedProgram(
        input.Program, input.Swizzles, input.ProgramIdentity, input.SwizzleIdentity);
    const uint16_t boolMask =
        prog.HasBranches ? PicaVertexProgramCpuDetail::PackBooleanUniformMask(*input.BooleanUniforms) : uint16_t{0U};
    auto& variant = PicaVertexProgramCpuDetail::GetFlatVariant(prog, input.EntryPoint, boolMask);
    if (!variant.StraightLine || variant.HasMova) {
        return nullptr;
    }
    if (!variant.StaticTaintReady) [[unlikely]] {
        PicaVertexProgramCpuDetail::BuildStaticTaint(variant);
    }
    return variant.StaticTaint.get();
}

// inputs: the 16 shader input registers of one vertex.
[[nodiscard]] inline PicaVertexProgramCpuResult EvaluatePicaVertexProgramOnCpu(
    const PicaVertexProgramCpuInput& input, const std::array<std::array<float, 4>, 16>& inputs) {
    PicaVertexProgramCpuResult result;
    if (input.FloatUniforms == nullptr || input.IntegerUniforms == nullptr ||
        input.BooleanUniforms == nullptr || input.Program.empty()) {
        return result;
    }
    auto& prog = PicaVertexProgramCpuDetail::GetDecodedProgram(
        input.Program, input.Swizzles, input.ProgramIdentity, input.SwizzleIdentity);
    if (input.Taint != nullptr) [[unlikely]] {
        const uint16_t boolMask =
            prog.HasBranches ? PicaVertexProgramCpuDetail::PackBooleanUniformMask(*input.BooleanUniforms)
                             : uint16_t{0U};
        auto& variant = PicaVertexProgramCpuDetail::GetFlatVariant(prog, input.EntryPoint, boolMask);
        if (variant.StraightLine) [[likely]] {
            if (!variant.HasMova) {
                if (!variant.StaticTaintReady) [[unlikely]] {
                    PicaVertexProgramCpuDetail::BuildStaticTaint(variant);
                }
                *input.Taint = *variant.StaticTaint;
                if (input.FloatUniformReads != nullptr) {
                    (*input.FloatUniformReads)[0] |= variant.StaticReadMask[0];
                    (*input.FloatUniformReads)[1] |= variant.StaticReadMask[1];
                }
                PicaVertexProgramCpuDetail::FastContext<false> ctx(
                    inputs, *input.FloatUniforms, *input.IntegerUniforms, *input.BooleanUniforms,
                    result.Outputs, variant.TempZeroMask);
                result.Completed = ctx.RunStraightLineSlice(variant.Insts.data(), variant.Insts.size());
                return result;
            }
            result.Completed =
                PicaVertexProgramCpuDetail::EvaluateWithTaintStraightLine(input, prog, variant, inputs, result);
            return result;
        }
        result.Completed = PicaVertexProgramCpuDetail::EvaluateWithTaint(input, prog, inputs, result);
        return result;
    }
    if (!prog.HasBranches) {
        const uint16_t tempMask =
            PicaVertexProgramCpuDetail::FastContext<false>::TempMaskFromCount(prog.TempInitCount);
        if (input.FloatUniformReads == nullptr) {
            PicaVertexProgramCpuDetail::FastContext<false> ctx(
                inputs, *input.FloatUniforms, *input.IntegerUniforms, *input.BooleanUniforms,
                result.Outputs, tempMask);
            result.Completed = ctx.RunStraightLine(prog, input.EntryPoint);
        } else {
            PicaVertexProgramCpuDetail::FastContext<true> ctx(
                inputs, *input.FloatUniforms, *input.IntegerUniforms, *input.BooleanUniforms,
                result.Outputs, tempMask);
            result.Completed = ctx.RunStraightLine(prog, input.EntryPoint);
            (*input.FloatUniformReads)[0] |= ctx.Read0;
            (*input.FloatUniformReads)[1] |= ctx.Read1;
        }
        return result;
    }
    const uint16_t boolMask = PicaVertexProgramCpuDetail::PackBooleanUniformMask(*input.BooleanUniforms);
    const auto& variant = PicaVertexProgramCpuDetail::GetFlatVariant(prog, input.EntryPoint, boolMask);
    if (variant.StraightLine) [[likely]] {
        if (input.FloatUniformReads == nullptr) {
            PicaVertexProgramCpuDetail::FastContext<false> ctx(
                inputs, *input.FloatUniforms, *input.IntegerUniforms, *input.BooleanUniforms,
                result.Outputs, variant.TempZeroMask);
            result.Completed = ctx.RunStraightLineSlice(variant.Insts.data(), variant.Insts.size());
        } else {
            PicaVertexProgramCpuDetail::FastContext<true> ctx(
                inputs, *input.FloatUniforms, *input.IntegerUniforms, *input.BooleanUniforms,
                result.Outputs, variant.TempZeroMask);
            result.Completed = ctx.RunStraightLineSlice(variant.Insts.data(), variant.Insts.size());
            (*input.FloatUniformReads)[0] |= ctx.Read0;
            (*input.FloatUniformReads)[1] |= ctx.Read1;
        }
        return result;
    }
    const uint16_t tempMask =
        PicaVertexProgramCpuDetail::FastContext<false>::TempMaskFromCount(prog.TempInitCount);
    if (input.FloatUniformReads == nullptr) {
        PicaVertexProgramCpuDetail::FastContext<false> ctx(
            inputs, *input.FloatUniforms, *input.IntegerUniforms, *input.BooleanUniforms,
            result.Outputs, tempMask);
        result.Completed = ctx.RunGeneral(prog, input.EntryPoint);
    } else {
        PicaVertexProgramCpuDetail::FastContext<true> ctx(
            inputs, *input.FloatUniforms, *input.IntegerUniforms, *input.BooleanUniforms,
            result.Outputs, tempMask);
        result.Completed = ctx.RunGeneral(prog, input.EntryPoint);
        (*input.FloatUniformReads)[0] |= ctx.Read0;
        (*input.FloatUniformReads)[1] |= ctx.Read1;
    }
    return result;
}

// Single-output specialization (for callers such as MeasureNdcUncached that
// only read the position output register): runs the backward-sliced straight-line
// instruction sequence for `outputReg` when boolean control flow flattens
// statically, skipping dead outputs and unused 256-byte zero-initializations.
// When FloatUniformReads is non-null, records the float uniform rows read by
// the slice that computes `outputReg` (exact for any caller whose result only
// depends on `outputReg`).
[[nodiscard]] inline bool EvaluatePicaVertexProgramOutputOnCpu(
    const PicaVertexProgramCpuInput& input, const std::array<std::array<float, 4>, 16>& inputs,
    uint8_t outputReg, std::array<float, 4>& outValue) {
    if (outputReg >= 16U || input.FloatUniforms == nullptr || input.IntegerUniforms == nullptr ||
        input.BooleanUniforms == nullptr || input.Program.empty() || input.Taint != nullptr) {
        return false;
    }
    auto& prog = PicaVertexProgramCpuDetail::GetDecodedProgram(
        input.Program, input.Swizzles, input.ProgramIdentity, input.SwizzleIdentity);
    const uint16_t boolMask =
        prog.HasBranches ? PicaVertexProgramCpuDetail::PackBooleanUniformMask(*input.BooleanUniforms) : uint16_t{0U};
    auto& variant = PicaVertexProgramCpuDetail::GetFlatVariant(prog, input.EntryPoint, boolMask);
    std::array<std::array<float, 4>, 16> outputs;
    if (variant.StraightLine) [[likely]] {
        const auto& slice = PicaVertexProgramCpuDetail::GetOutputSlice(variant, outputReg);
        if (slice.NeedsTargetZero) {
            outputs[outputReg] = {};
        }
        bool completed = false;
        if (input.FloatUniformReads == nullptr) {
            PicaVertexProgramCpuDetail::FastContext<false> ctx(
                inputs, *input.FloatUniforms, *input.IntegerUniforms, *input.BooleanUniforms,
                outputs, slice.TempZeroMask);
            completed = ctx.RunStraightLineSlice(slice.Insts.data(), slice.Insts.size());
        } else {
            PicaVertexProgramCpuDetail::FastContext<true> ctx(
                inputs, *input.FloatUniforms, *input.IntegerUniforms, *input.BooleanUniforms,
                outputs, slice.TempZeroMask);
            completed = ctx.RunStraightLineSlice(slice.Insts.data(), slice.Insts.size());
            (*input.FloatUniformReads)[0] |= ctx.Read0;
            (*input.FloatUniformReads)[1] |= ctx.Read1;
        }
        if (completed) {
            outValue = outputs[outputReg];
        }
        return completed;
    }
    // PICA200 output registers are write-only, so even on the RunGeneral fallback
    // only the requested output register needs zero-initialization.
    outputs[outputReg] = {};
    const uint16_t tempMask =
        PicaVertexProgramCpuDetail::FastContext<false>::TempMaskFromCount(prog.TempInitCount);
    bool completed = false;
    if (input.FloatUniformReads == nullptr) {
        PicaVertexProgramCpuDetail::FastContext<false> ctx(
            inputs, *input.FloatUniforms, *input.IntegerUniforms, *input.BooleanUniforms,
            outputs, tempMask);
        completed = ctx.RunGeneral(prog, input.EntryPoint);
    } else {
        PicaVertexProgramCpuDetail::FastContext<true> ctx(
            inputs, *input.FloatUniforms, *input.IntegerUniforms, *input.BooleanUniforms,
            outputs, tempMask);
        completed = ctx.RunGeneral(prog, input.EntryPoint);
        (*input.FloatUniformReads)[0] |= ctx.Read0;
        (*input.FloatUniformReads)[1] |= ctx.Read1;
    }
    if (completed) {
        outValue = outputs[outputReg];
    }
    return completed;
}

} // namespace Sm3dlNativeGame
