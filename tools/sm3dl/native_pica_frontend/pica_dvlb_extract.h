#pragma once

// Offline extractor for 3DS SHBIN (DVLB / DVLP / DVLE) vertex programs from raw
// binaries, SARC/NARC containers, or Yaz0 (.szs) archives. Produces synthetic
// Oot3dPicaDrawPacket + Oot3dPicaDecodedDrawState pairs so deko3d shader packs
// can precompile every vertex stage of a title ahead of time without waiting to
// encounter every scene at runtime.

#include "oot3d_native_pica_draw_state.h"
#include "oot3d_native_pica_frontend.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <vector>

namespace Oot3dNativeGame {

struct ExtractedPicaDvlbVertexProgram {
    size_t DvlbOffset = 0;
    uint32_t DvleIndex = 0;
    uint16_t MainOffset = 0;
    uint16_t OutputMask = 0;
    bool SubsetVariant = false;
    Oot3dPicaDrawPacket Packet;
    Oot3dPicaDecodedDrawState State;
};

namespace PicaDvlbDetail {

[[nodiscard]] inline uint16_t ReadLe16(std::span<const uint8_t> data,
                                       size_t offset) noexcept {
    uint16_t value = 0;
    std::memcpy(&value, data.data() + offset, sizeof(value));
    return value;
}

[[nodiscard]] inline uint32_t ReadLe32(std::span<const uint8_t> data,
                                       size_t offset) noexcept {
    uint32_t value = 0;
    std::memcpy(&value, data.data() + offset, sizeof(value));
    return value;
}

[[nodiscard]] inline uint32_t ReadBe32(std::span<const uint8_t> data,
                                       size_t offset) noexcept {
    return (static_cast<uint32_t>(data[offset]) << 24U) |
           (static_cast<uint32_t>(data[offset + 1U]) << 16U) |
           (static_cast<uint32_t>(data[offset + 2U]) << 8U) |
           static_cast<uint32_t>(data[offset + 3U]);
}

struct SemanticRange {
    uint8_t First = 0x1FU;
    uint8_t Count = 0U;
    uint8_t TexcoordTier = 0U; // 1=tc0/tc0w, 2=tc1, 3=tc2
};

// 3dbrew SHBIN DVLE output register table types.
[[nodiscard]] inline SemanticRange MapDvleOutputType(uint16_t type) noexcept {
    switch (type) {
        case 0U: return {0U, 4U, 0U};   // RESULT_POSITION
        case 1U: return {4U, 4U, 0U};   // RESULT_NORMALQUAT
        case 2U: return {8U, 4U, 0U};   // RESULT_COLOR
        case 3U: return {12U, 2U, 1U};  // RESULT_TEXCOORD0
        case 4U: return {16U, 1U, 1U};  // RESULT_TEXCOORD0W
        case 5U: return {14U, 2U, 2U};  // RESULT_TEXCOORD1
        case 6U: return {22U, 2U, 3U};  // RESULT_TEXCOORD2
        case 8U: return {18U, 3U, 0U};  // RESULT_VIEW
        default: return {0x1FU, 0U, 0U};
    }
}

inline ExtractedPicaDvlbVertexProgram BuildExtractedProgram(
    const Oot3dPicaShaderState& vertexShader, size_t dvlbOffset,
    uint32_t dvleIndex, uint16_t mainOffset, uint16_t outMask,
    const std::array<uint32_t, 16>& registerOutmaps, bool subsetVariant) {
    ExtractedPicaDvlbVertexProgram item;
    item.DvlbOffset = dvlbOffset;
    item.DvleIndex = dvleIndex;
    item.MainOffset = mainOffset;
    item.OutputMask = outMask;
    item.SubsetVariant = subsetVariant;
    item.Packet.VertexShader = vertexShader;

    size_t packedCount = 0U;
    for (size_t reg = 0U; reg < 16U; ++reg) {
        if ((outMask & (1U << reg)) == 0U) {
            continue;
        }
        if (packedCount < 7U) {
            item.Packet.Registers[0x50U + packedCount] = registerOutmaps[reg];
        }
        ++packedCount;
    }
    for (size_t rem = packedCount; rem < 7U; ++rem) {
        item.Packet.Registers[0x50U + rem] = 0x1F1F1F1FU;
    }
    item.Packet.Registers[0x4FU] =
        packedCount > 0U ? static_cast<uint32_t>(packedCount - 1U) : 0U;
    item.Packet.Registers[0x2BAU] = mainOffset;
    item.Packet.Registers[0x2BDU] = outMask;

    item.State.ShaderInterface.GeometryShaderEnabled = false;
    item.State.ShaderInterface.VertexMainOffset = mainOffset;
    item.State.ShaderInterface.OutputMask = outMask;
    return item;
}

} // namespace PicaDvlbDetail

// If `bytes` begins with a valid Yaz0 header, decompresses and returns the
// payload; if `bytes` does not start with "Yaz0", returns a copy of `bytes`.
// Returns an empty vector if a Yaz0 stream is truncated or corrupt.
[[nodiscard]] inline std::vector<uint8_t> DecompressYaz0IfNeeded(
    std::span<const uint8_t> bytes,
    size_t maxUncompressedBytes = 64U * 1024U * 1024U) {
    if (bytes.size() < 4U || std::memcmp(bytes.data(), "Yaz0", 4U) != 0) {
        return std::vector<uint8_t>(bytes.begin(), bytes.end());
    }
    if (bytes.size() < 16U) {
        return {};
    }
    const uint32_t uncompressedSize = PicaDvlbDetail::ReadBe32(bytes, 4U);
    if (uncompressedSize > maxUncompressedBytes) {
        return {};
    }
    std::vector<uint8_t> out(uncompressedSize, 0U);
    size_t src = 16U;
    size_t dst = 0U;
    while (dst < uncompressedSize) {
        if (src >= bytes.size()) {
            return {};
        }
        const uint8_t header = bytes[src++];
        for (int bit = 7; bit >= 0 && dst < uncompressedSize; --bit) {
            if ((header & (1U << bit)) != 0U) {
                if (src >= bytes.size()) {
                    return {};
                }
                out[dst++] = bytes[src++];
            } else {
                if (src + 2U > bytes.size()) {
                    return {};
                }
                const uint8_t b1 = bytes[src++];
                const uint8_t b2 = bytes[src++];
                const size_t dist =
                    ((static_cast<size_t>(b1 & 0x0FU) << 8U) | b2) + 1U;
                size_t length = static_cast<size_t>(b1 >> 4U) + 2U;
                if (length == 2U) {
                    if (src >= bytes.size()) {
                        return {};
                    }
                    length = static_cast<size_t>(bytes[src++]) + 0x12U;
                }
                if (dist > dst || dst + length > uncompressedSize) {
                    return {};
                }
                for (size_t copy = 0U; copy < length; ++copy) {
                    out[dst] = out[dst - dist];
                    ++dst;
                }
            }
        }
    }
    return out;
}

[[nodiscard]] inline std::vector<ExtractedPicaDvlbVertexProgram>
ExtractPicaDvlbVertexPrograms(std::span<const uint8_t> raw,
                              bool includeTrailingTexcoordSubsets = true) {
    using namespace PicaDvlbDetail;
    std::vector<ExtractedPicaDvlbVertexProgram> results;
    if (raw.size() < 44U) {
        return results;
    }

    for (size_t idx = 0U; idx + 44U <= raw.size(); ++idx) {
        if (raw[idx] != 'D' || raw[idx + 1U] != 'V' || raw[idx + 2U] != 'L' ||
            raw[idx + 3U] != 'B') {
            continue;
        }
        const uint32_t dvleCount = ReadLe32(raw, idx + 4U);
        if (dvleCount == 0U || dvleCount > 64U) {
            continue;
        }
        const size_t dvlpOffset = idx + 8U + static_cast<size_t>(dvleCount) * 4U;
        if (dvlpOffset + 28U > raw.size() ||
            std::memcmp(raw.data() + dvlpOffset, "DVLP", 4U) != 0) {
            continue;
        }

        const uint32_t codeOffset = ReadLe32(raw, dvlpOffset + 8U);
        const uint32_t codeWords = ReadLe32(raw, dvlpOffset + 12U);
        const uint32_t swizOffset = ReadLe32(raw, dvlpOffset + 16U);
        const uint32_t swizWords = ReadLe32(raw, dvlpOffset + 20U);
        // 3dbrew SHBIN DVLP: each operand descriptor entry is 8 bytes
        // ({uint32_t opdesc, uint32_t component_read_mask}).
        if (codeWords == 0U ||
            codeWords > Oot3dPicaShaderState::MaximumProgramWords ||
            swizWords > Oot3dPicaShaderState::MaximumSwizzleWords ||
            codeOffset > raw.size() - dvlpOffset ||
            static_cast<size_t>(codeWords) * 4U >
                raw.size() - dvlpOffset - codeOffset ||
            swizOffset > raw.size() - dvlpOffset ||
            static_cast<size_t>(swizWords) * 8U >
                raw.size() - dvlpOffset - swizOffset) {
            continue;
        }

        Oot3dPicaShaderState vertexShader;
        vertexShader.ProgramWordCount = codeWords;
        vertexShader.SwizzleWordCount = swizWords;
        std::memcpy(vertexShader.Program.data(),
                    raw.data() + dvlpOffset + codeOffset,
                    static_cast<size_t>(codeWords) * sizeof(uint32_t));
        for (uint32_t si = 0U; si < swizWords; ++si) {
            vertexShader.Swizzles[si] =
                ReadLe32(raw, dvlpOffset + swizOffset + static_cast<size_t>(si) * 8U);
        }

        for (uint32_t di = 0U; di < dvleCount; ++di) {
            const uint32_t dvleRel = ReadLe32(raw, idx + 8U + di * 4U);
            if (dvleRel > raw.size() - idx) {
                continue;
            }
            const size_t dvle = idx + dvleRel;
            if (dvle + 0x38U > raw.size() ||
                std::memcmp(raw.data() + dvle, "DVLE", 4U) != 0) {
                continue;
            }
            const uint8_t isGeo = raw[dvle + 6U];
            if (isGeo != 0U) {
                continue;
            }
            const uint32_t mainOffset32 = ReadLe32(raw, dvle + 8U);
            if (mainOffset32 >= codeWords) {
                continue;
            }
            const uint16_t mainOffset = static_cast<uint16_t>(mainOffset32);
            uint16_t declaredOutMask = ReadLe16(raw, dvle + 0x12U);

            const uint32_t outTblOffset = ReadLe32(raw, dvle + 0x28U);
            const uint32_t outTblCount = ReadLe32(raw, dvle + 0x2CU);
            if (outTblCount > 64U || outTblOffset > raw.size() - dvle ||
                static_cast<size_t>(outTblCount) * 8U >
                    raw.size() - dvle - outTblOffset) {
                continue;
            }

            std::array<std::array<uint8_t, 4>, 16> regBytes{};
            for (auto& bytes4 : regBytes) {
                bytes4.fill(0x1FU);
            }
            // Track registers whose ONLY semantics belong to a single texcoord
            // tier (1=tc0/tc0w, 2=tc1, 3=tc2) so optional SH_OUTATTR_MASK trims
            // can also be precompiled.
            std::array<uint8_t, 16> regPureTexcoordTier{};
            std::array<bool, 16> regHasNonTexcoord{};
            uint16_t inferredMask = 0U;

            for (uint32_t oi = 0U; oi < outTblCount; ++oi) {
                const size_t entry = dvle + outTblOffset + oi * 8U;
                const uint16_t outType = ReadLe16(raw, entry);
                const uint16_t regId = ReadLe16(raw, entry + 2U);
                const uint16_t compMask = ReadLe16(raw, entry + 4U) & 0xFU;
                if (regId >= 16U || compMask == 0U) {
                    continue;
                }
                inferredMask |= static_cast<uint16_t>(1U << regId);
                const SemanticRange range = MapDvleOutputType(outType);
                if (range.Count == 0U) {
                    continue;
                }
                if (range.TexcoordTier == 0U) {
                    regHasNonTexcoord[regId] = true;
                    regPureTexcoordTier[regId] = 0U;
                } else if (!regHasNonTexcoord[regId]) {
                    if (regPureTexcoordTier[regId] == 0U ||
                        regPureTexcoordTier[regId] == range.TexcoordTier) {
                        regPureTexcoordTier[regId] = range.TexcoordTier;
                    } else {
                        // Mixed e.g. tc0.xy + tc1.zw in one register: only mask
                        // if all texcoords from its lowest tier up are dropped.
                        regPureTexcoordTier[regId] =
                            std::min(regPureTexcoordTier[regId],
                                     range.TexcoordTier);
                    }
                }
                uint8_t ordinal = 0U;
                for (uint8_t comp = 0U; comp < 4U; ++comp) {
                    if ((compMask & (1U << comp)) != 0U) {
                        if (ordinal < range.Count) {
                            regBytes[regId][comp] =
                                static_cast<uint8_t>(range.First + ordinal);
                        }
                        ++ordinal;
                    }
                }
            }

            if (declaredOutMask == 0U) {
                declaredOutMask = inferredMask;
            }
            if (declaredOutMask == 0U) {
                continue;
            }

            std::array<uint32_t, 16> registerOutmaps{};
            for (size_t reg = 0U; reg < 16U; ++reg) {
                registerOutmaps[reg] =
                    static_cast<uint32_t>(regBytes[reg][0]) |
                    (static_cast<uint32_t>(regBytes[reg][1]) << 8U) |
                    (static_cast<uint32_t>(regBytes[reg][2]) << 16U) |
                    (static_cast<uint32_t>(regBytes[reg][3]) << 24U);
            }

            results.push_back(BuildExtractedProgram(
                vertexShader, idx, di, mainOffset, declaredOutMask,
                registerOutmaps, false));

            if (includeTrailingTexcoordSubsets) {
                for (uint8_t dropFromTier = 3U; dropFromTier >= 1U;
                     --dropFromTier) {
                    uint16_t subMask = declaredOutMask;
                    for (size_t reg = 0U; reg < 16U; ++reg) {
                        if (!regHasNonTexcoord[reg] &&
                            regPureTexcoordTier[reg] >= dropFromTier) {
                            subMask = static_cast<uint16_t>(
                                subMask & ~(1U << reg));
                        }
                    }
                    if (subMask == 0U || subMask == declaredOutMask) {
                        continue;
                    }
                    const bool alreadyAdded = std::any_of(
                        results.rbegin(), results.rend(),
                        [&](const ExtractedPicaDvlbVertexProgram& prev) {
                            return prev.DvlbOffset == idx &&
                                   prev.DvleIndex == di &&
                                   prev.OutputMask == subMask;
                        });
                    if (!alreadyAdded) {
                        results.push_back(BuildExtractedProgram(
                            vertexShader, idx, di, mainOffset, subMask,
                            registerOutmaps, true));
                    }
                }
            }
        }
    }

    return results;
}

} // namespace Oot3dNativeGame
