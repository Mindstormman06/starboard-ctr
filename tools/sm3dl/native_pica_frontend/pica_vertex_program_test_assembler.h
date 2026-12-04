#pragma once

// Assembler for hand-written PICA200 vertex programs, for host tests only.
// The encoders are written from 3dbrew's "Shader Instruction Set" tables
// (formats 1, 1i, 1u, 1c, 2, 3, 5, 5i and the operand descriptor),
// independently of the decoder in pica_vertex_program_cpu.h.

#include <array>
#include <cstdint>
#include <string_view>

namespace PicaVertexProgramTestAssembler {

// --- opcodes ---------------------------------------------------------------
enum : uint32_t {
    ADD = 0x00, DP3 = 0x01, DP4 = 0x02, DPH = 0x03, DST = 0x04, EX2 = 0x05, LG2 = 0x06, LITP = 0x07,
    MUL = 0x08, SGE = 0x09, SLT = 0x0A, FLR = 0x0B, MAX = 0x0C, MIN = 0x0D, RCP = 0x0E, RSQ = 0x0F,
    MOVA = 0x12, MOV = 0x13, DPHI = 0x18, DSTI = 0x19, SGEI = 0x1A, SLTI = 0x1B,
    BREAK = 0x20, NOP = 0x21, END = 0x22, BREAKC = 0x23, CALL = 0x24, CALLC = 0x25, CALLU = 0x26,
    IFU = 0x27, IFC = 0x28, LOOP = 0x29, EMIT = 0x2A, JMPC = 0x2C, JMPU = 0x2D,
};

// --- registers ---------------------------------------------------------------
constexpr uint32_t V(uint32_t n) { return n; }            // input (source)
constexpr uint32_t O(uint32_t n) { return n; }            // output (destination)
constexpr uint32_t R(uint32_t n) { return 0x10U + n; }    // temporary (source and destination)
constexpr uint32_t C(uint32_t n) { return 0x20U + n; }    // float uniform (7-bit source fields only)

// Address register index field.
enum : uint32_t { NoIndex = 0, A0X = 1, A0Y = 2, AL = 3 };
// Comparison operators and condition operators.
enum : uint32_t { EQ = 0, NE = 1, LT = 2, LE = 3, GT = 4, GE = 5 };
enum : uint32_t { CondOr = 0, CondAnd = 1, CondX = 2, CondY = 3 };

// --- instruction encoders (bit offsets from 3dbrew) --------------------------
// Format 1 and 1u: DESC 0x0/7, SRC2 0x7/5, SRC1 0xC/7, IDX_1 0x13/2, DST 0x15/5, opcode 0x1A/6.
constexpr uint32_t F1(uint32_t opcode, uint32_t dst, uint32_t src1, uint32_t src2, uint32_t desc,
                      uint32_t index = NoIndex) {
    return (opcode << 26U) | (dst << 21U) | (index << 19U) | (src1 << 12U) | (src2 << 7U) | desc;
}
// Format 1i: DESC 0x0/7, SRC2 0x7/7, SRC1 0xE/5, IDX_2 0x13/2, DST 0x15/5, opcode 0x1A/6.
constexpr uint32_t F1i(uint32_t opcode, uint32_t dst, uint32_t src1, uint32_t src2, uint32_t desc,
                       uint32_t index = NoIndex) {
    return (opcode << 26U) | (dst << 21U) | (index << 19U) | (src1 << 14U) | (src2 << 7U) | desc;
}
// Format 1c: CMPY 0x15/3, CMPX 0x18/3, opcode 0x1B/5 (0x2E and 0x2F share the top five bits).
constexpr uint32_t Cmp(uint32_t src1, uint32_t src2, uint32_t cmpX, uint32_t cmpY, uint32_t desc,
                       uint32_t index = NoIndex) {
    return (0x17U << 27U) | (cmpX << 24U) | (cmpY << 21U) | (index << 19U) | (src1 << 12U) | (src2 << 7U) | desc;
}
// Format 2: NUM 0x0/8, DST 0xA/12, CONDOP 0x16/2, REFY 0x18/1, REFX 0x19/1, opcode 0x1A/6.
constexpr uint32_t F2(uint32_t opcode, uint32_t dst, uint32_t num, uint32_t condOp = 0, bool refX = false,
                      bool refY = false) {
    return (opcode << 26U) | (uint32_t{refX} << 25U) | (uint32_t{refY} << 24U) | (condOp << 22U) | (dst << 10U) | num;
}
// Format 3: NUM 0x0/8, DST 0xA/12, constant id 0x16/4, opcode 0x1A/6.
constexpr uint32_t F3(uint32_t opcode, uint32_t dst, uint32_t num, uint32_t id) {
    return (opcode << 26U) | (id << 22U) | (dst << 10U) | num;
}
// Format 5: DESC 0x0/5, SRC3 0x5/5, SRC2 0xA/7, SRC1 0x11/5, IDX_2 0x16/2, DST 0x18/5, opcode 0x1D/3 = 7.
constexpr uint32_t Mad(uint32_t dst, uint32_t src1, uint32_t src2, uint32_t src3, uint32_t desc,
                       uint32_t index = NoIndex) {
    return (7U << 29U) | (dst << 24U) | (index << 22U) | (src1 << 17U) | (src2 << 10U) | (src3 << 5U) | desc;
}
// Format 5i: DESC 0x0/5, SRC3 0x5/7, SRC2 0xC/5, SRC1 0x11/5, IDX_3 0x16/2, DST 0x18/5, opcode 0x1D/3 = 6.
constexpr uint32_t Madi(uint32_t dst, uint32_t src1, uint32_t src2, uint32_t src3, uint32_t desc,
                        uint32_t index = NoIndex) {
    return (6U << 29U) | (dst << 24U) | (index << 22U) | (src1 << 17U) | (src2 << 12U) | (src3 << 5U) | desc;
}

// --- operand descriptor -------------------------------------------------------
// Component selector: component 0 in the two highest bits, component 3 in the lowest.
inline uint32_t Selector(std::string_view components) {
    uint32_t selector = 0;
    for (size_t index = 0; index < 4U; ++index) {
        const uint32_t value = static_cast<uint32_t>(std::string_view("xyzw").find(components[index]));
        selector |= value << ((3U - index) * 2U);
    }
    return selector;
}

// mask: any of "xyzw" (bit 3 = x ... bit 0 = w). Each source: four components,
// with a leading '-' for the negation bit. Source 1 at bit 4, 2 at 13, 3 at 22.
inline uint32_t Descriptor(std::string_view mask, std::string_view source1 = "xyzw", std::string_view source2 = "xyzw",
                    std::string_view source3 = "xyzw") {
    uint32_t descriptor = 0;
    for (const char component : mask) {
        descriptor |= 0x8U >> static_cast<uint32_t>(std::string_view("xyzw").find(component));
    }
    const std::array<std::string_view, 3> sources{source1, source2, source3};
    for (uint32_t operand = 0; operand < 3U; ++operand) {
        std::string_view source = sources[operand];
        const uint32_t base = 4U + 9U * operand;
        if (source.front() == '-') {
            descriptor |= 1U << base;
            source.remove_prefix(1U);
        }
        descriptor |= Selector(source) << (base + 1U);
    }
    return descriptor;
}

} // namespace PicaVertexProgramTestAssembler
