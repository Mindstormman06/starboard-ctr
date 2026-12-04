#pragma once

#include "oot3d_native_pica_frontend.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

namespace Oot3dNativeGame {

enum class Oot3dPicaVertexFormat : uint8_t {
    SignedByte = 0,
    UnsignedByte = 1,
    SignedShort = 2,
    Float = 3,
};

enum class Oot3dPicaPrimitiveTopology : uint8_t {
    TriangleList = 0,
    TriangleStrip = 1,
    TriangleFan = 2,
    GeometryShader = 3,
};

enum class Oot3dPicaCullMode : uint8_t {
    KeepAll = 0,
    KeepClockwise = 1,
    KeepCounterClockwise = 2,
};

enum class Oot3dPicaScissorMode : uint8_t {
    Disabled = 0,
    Exclude = 1,
    Include = 3,
};

enum class Oot3dPicaCompareFunction : uint8_t {
    Never = 0,
    Always = 1,
    Equal = 2,
    NotEqual = 3,
    Less = 4,
    LessOrEqual = 5,
    Greater = 6,
    GreaterOrEqual = 7,
};

enum class Oot3dPicaStencilAction : uint8_t {
    Keep = 0,
    Zero = 1,
    Replace = 2,
    Increment = 3,
    Decrement = 4,
    Invert = 5,
    IncrementWrap = 6,
    DecrementWrap = 7,
};

enum class Oot3dPicaBlendEquation : uint8_t {
    Add = 0,
    Subtract = 1,
    ReverseSubtract = 2,
    Minimum = 3,
    Maximum = 4,
};

enum class Oot3dPicaBlendFactor : uint8_t {
    Zero = 0,
    One = 1,
    SourceColor = 2,
    OneMinusSourceColor = 3,
    DestinationColor = 4,
    OneMinusDestinationColor = 5,
    SourceAlpha = 6,
    OneMinusSourceAlpha = 7,
    DestinationAlpha = 8,
    OneMinusDestinationAlpha = 9,
    ConstantColor = 10,
    OneMinusConstantColor = 11,
    ConstantAlpha = 12,
    OneMinusConstantAlpha = 13,
    SourceAlphaSaturate = 14,
};

enum class Oot3dPicaLogicOperation : uint8_t {
    Clear = 0,
    And = 1,
    AndReverse = 2,
    Copy = 3,
    Set = 4,
    CopyInverted = 5,
    NoOp = 6,
    Invert = 7,
    Nand = 8,
    Or = 9,
    Nor = 10,
    Xor = 11,
    Equivalent = 12,
    AndInverted = 13,
    OrReverse = 14,
    OrInverted = 15,
};

inline constexpr Oot3dPicaUninitializedTag kOot3dPicaUninitialized{};

struct Oot3dPicaVertexAttributeState {
    Oot3dPicaVertexFormat Format = Oot3dPicaVertexFormat::SignedByte;
    uint8_t ComponentCount = 1;
    bool Default = true;
};

struct Oot3dPicaVertexLoaderState {
    uint32_t DataOffset;
    uint32_t PhysicalAddress;
    uint8_t ByteStride;
    uint8_t ComponentCount;
    std::array<uint8_t, 12> Components;
};

struct Oot3dPicaVertexInputState {
    Oot3dPicaVertexInputState() noexcept
        : PhysicalBaseAddress(0),
          AttributeCount(0),
          Attributes{},
          Loaders{},
          Indexed(false),
          IndicesAre16Bit(false),
          IndexPhysicalAddress(0),
          VertexCount(0),
          VertexOffset(0) {}
    explicit Oot3dPicaVertexInputState(Oot3dPicaUninitializedTag) noexcept {}

    uint32_t PhysicalBaseAddress;
    uint8_t AttributeCount;
    std::array<Oot3dPicaVertexAttributeState, 16> Attributes;
    std::array<Oot3dPicaVertexLoaderState, 12> Loaders;
    bool Indexed;
    bool IndicesAre16Bit;
    uint32_t IndexPhysicalAddress;
    uint32_t VertexCount;
    uint32_t VertexOffset;
};

struct Oot3dPicaTextureState {
    bool Enabled = false;
    uint16_t Width = 0;
    uint16_t Height = 0;
    uint32_t PhysicalAddress = 0;
    uint8_t Format = 0;
    uint8_t Type = 0;
    uint8_t WrapS = 0;
    uint8_t WrapT = 0;
    bool MinLinear = false;
    bool MagLinear = false;
    bool MipLinear = false;
    int16_t LodBiasRaw = 0;
    uint8_t MinMipLevel = 0;
    uint8_t MaxMipLevel = 0;
};

uint8_t Oot3dPicaTextureMipLevelCount(
    const Oot3dPicaTextureState& texture) noexcept;

std::optional<size_t> Oot3dPicaTextureMipLevelByteSize(
    const Oot3dPicaTextureState& texture, uint8_t level) noexcept;

std::optional<size_t> Oot3dPicaTextureMipChainByteSize(
    const Oot3dPicaTextureState& texture) noexcept;

struct Oot3dPicaFramebufferState {
    Oot3dPicaFramebufferState() noexcept
        : ColorPhysicalAddress(0),
          DepthPhysicalAddress(0),
          Width(0),
          Height(0),
          ColorFormat(0),
          DepthFormat(0),
          Flipped(false),
          ColorWriteEnabled(false),
          DepthStencilWriteEnabled(false) {}
    explicit Oot3dPicaFramebufferState(Oot3dPicaUninitializedTag) noexcept {}

    uint32_t ColorPhysicalAddress;
    uint32_t DepthPhysicalAddress;
    uint16_t Width;
    uint16_t Height;
    uint8_t ColorFormat;
    uint8_t DepthFormat;
    bool Flipped;
    bool ColorWriteEnabled;
    bool DepthStencilWriteEnabled;
};

struct Oot3dPicaViewportState {
    Oot3dPicaViewportState() noexcept
        : HalfWidth(0.0F),
          HalfHeight(0.0F),
          DepthRange(0.0F),
          NearPlane(0.0F),
          CornerX(0),
          CornerY(0),
          ZBuffering(false),
          WidePlacement(0),
          WideCanvasShift(0.0F) {}
    explicit Oot3dPicaViewportState(Oot3dPicaUninitializedTag) noexcept {}

    float HalfWidth;
    float HalfHeight;
    float DepthRange;
    float NearPlane;
    int16_t CornerX;
    int16_t CornerY;
    bool ZBuffering;
    // Placement on a widened (widescreen) top-screen target, chosen by the
    // single-screen composer (PicaDrawView::WidescreenPlacement): 0 = the
    // backend's rules, 1 = stretched like the scene, 2 = native proportions
    // on a canvas moved along the target's Y by WideCanvasShift (-1 = at
    // Y 0, 0 = centred, +1 = at the end). Not PICA state.
    uint8_t WidePlacement;
    float WideCanvasShift;
};

struct Oot3dPicaScissorState {
    Oot3dPicaScissorState() noexcept
        : Mode(Oot3dPicaScissorMode::Disabled), X1(0), Y1(0), X2(0), Y2(0) {}
    explicit Oot3dPicaScissorState(Oot3dPicaUninitializedTag) noexcept {}

    Oot3dPicaScissorMode Mode;
    uint16_t X1;
    uint16_t Y1;
    uint16_t X2;
    uint16_t Y2;
};

// The scissor of a draw whose viewport `from` was replaced by `to` (an
// element of the lower screen that the single-screen composer moves to the
// upper image): the same rectangle relative to the viewport, with its edges
// rounded outwards and cut to the PICA range. On a 3DS the game's scissor
// (the lower screen's part of the target) clips what such a draw puts
// outside its screen; the moved rectangle clips the same on the upper image.
// Only an Include scissor is moved; anything else stays disabled, and so
// does a rectangle that ends up empty (the draw is then entirely outside).
[[nodiscard]] inline Oot3dPicaScissorState MoveOot3dPicaScissor(const Oot3dPicaScissorState& guest,
                                                                const Oot3dPicaViewportState& from,
                                                                const Oot3dPicaViewportState& to) noexcept {
    Oot3dPicaScissorState moved;
    if (guest.Mode != Oot3dPicaScissorMode::Include || guest.X2 < guest.X1 || guest.Y2 < guest.Y1 ||
        !(from.HalfWidth > 0.0F) || !(from.HalfHeight > 0.0F) || !(to.HalfWidth > 0.0F) || !(to.HalfHeight > 0.0F)) {
        return moved;
    }
    const auto map = [](float edge, float fromCorner, float fromHalf, float toCorner, float toHalf) {
        return toCorner + (edge - fromCorner) * (toHalf / fromHalf);
    };
    const float left = map(static_cast<float>(guest.X1), static_cast<float>(from.CornerX), from.HalfWidth,
                           static_cast<float>(to.CornerX), to.HalfWidth);
    const float right = map(static_cast<float>(guest.X2) + 1.0F, static_cast<float>(from.CornerX), from.HalfWidth,
                            static_cast<float>(to.CornerX), to.HalfWidth);
    const float top = map(static_cast<float>(guest.Y1), static_cast<float>(from.CornerY), from.HalfHeight,
                          static_cast<float>(to.CornerY), to.HalfHeight);
    const float bottom = map(static_cast<float>(guest.Y2) + 1.0F, static_cast<float>(from.CornerY), from.HalfHeight,
                             static_cast<float>(to.CornerY), to.HalfHeight);
    constexpr float kLast = 1023.0F;
    const float x1 = left <= 0.0F ? 0.0F : static_cast<float>(static_cast<int32_t>(left));
    const float y1 = top <= 0.0F ? 0.0F : static_cast<float>(static_cast<int32_t>(top));
    // The last included line: one before the outward-rounded far edge.
    const auto lastLine = [](float edge) {
        const float whole = static_cast<float>(static_cast<int32_t>(edge));
        return (whole < edge ? whole + 1.0F : whole) - 1.0F;
    };
    const float x2 = right > kLast + 1.0F ? kLast : lastLine(right);
    const float y2 = bottom > kLast + 1.0F ? kLast : lastLine(bottom);
    if (x2 < x1 || y2 < y1 || x1 > kLast || y1 > kLast) {
        return moved;
    }
    moved.Mode = Oot3dPicaScissorMode::Include;
    moved.X1 = static_cast<uint16_t>(x1);
    moved.Y1 = static_cast<uint16_t>(y1);
    moved.X2 = static_cast<uint16_t>(x2);
    moved.Y2 = static_cast<uint16_t>(y2);
    return moved;
}

struct Oot3dPicaStencilState {
    Oot3dPicaStencilState() noexcept
        : Enabled(false),
          Compare(Oot3dPicaCompareFunction::Always),
          Reference(0),
          CompareMask(0),
          WriteMask(0),
          Fail(Oot3dPicaStencilAction::Keep),
          DepthFail(Oot3dPicaStencilAction::Keep),
          Pass(Oot3dPicaStencilAction::Keep) {}
    explicit Oot3dPicaStencilState(Oot3dPicaUninitializedTag) noexcept {}

    bool Enabled;
    Oot3dPicaCompareFunction Compare;
    uint8_t Reference;
    uint8_t CompareMask;
    uint8_t WriteMask;
    Oot3dPicaStencilAction Fail;
    Oot3dPicaStencilAction DepthFail;
    Oot3dPicaStencilAction Pass;
};

struct Oot3dPicaDepthState {
    Oot3dPicaDepthState() noexcept
        : TestEnabled(false),
          WriteEnabled(false),
          Compare(Oot3dPicaCompareFunction::Always) {}
    explicit Oot3dPicaDepthState(Oot3dPicaUninitializedTag) noexcept {}

    bool TestEnabled;
    bool WriteEnabled;
    Oot3dPicaCompareFunction Compare;
};

struct Oot3dPicaBlendState {
    Oot3dPicaBlendState() noexcept
        : Enabled(false),
          ColorEquation(Oot3dPicaBlendEquation::Add),
          AlphaEquation(Oot3dPicaBlendEquation::Add),
          SourceColor(Oot3dPicaBlendFactor::One),
          DestinationColor(Oot3dPicaBlendFactor::Zero),
          SourceAlpha(Oot3dPicaBlendFactor::One),
          DestinationAlpha(Oot3dPicaBlendFactor::Zero),
          ConstantColor{} {}
    explicit Oot3dPicaBlendState(Oot3dPicaUninitializedTag) noexcept {}

    bool Enabled;
    Oot3dPicaBlendEquation ColorEquation;
    Oot3dPicaBlendEquation AlphaEquation;
    Oot3dPicaBlendFactor SourceColor;
    Oot3dPicaBlendFactor DestinationColor;
    Oot3dPicaBlendFactor SourceAlpha;
    Oot3dPicaBlendFactor DestinationAlpha;
    std::array<float, 4> ConstantColor;
};

struct Oot3dPicaOutputMergerState {
    Oot3dPicaOutputMergerState() noexcept
        : FragmentOperationMode(0),
          ColorWriteMask(0),
          LogicOperation(Oot3dPicaLogicOperation::Copy),
          Depth(),
          Stencil(),
          Blend() {}
    explicit Oot3dPicaOutputMergerState(Oot3dPicaUninitializedTag tag) noexcept
        : Depth(tag), Stencil(tag), Blend(tag) {}

    uint8_t FragmentOperationMode;
    uint8_t ColorWriteMask;
    Oot3dPicaLogicOperation LogicOperation;
    Oot3dPicaDepthState Depth;
    Oot3dPicaStencilState Stencil;
    Oot3dPicaBlendState Blend;
};

struct Oot3dPicaShaderInterfaceState {
    Oot3dPicaShaderInterfaceState() noexcept
        : GeometryShaderEnabled(false),
          VertexMainOffset(0),
          MaximumInputAttribute(0),
          InputRegisterByAttribute{},
          OutputMask(0) {}
    explicit Oot3dPicaShaderInterfaceState(Oot3dPicaUninitializedTag) noexcept {}

    bool GeometryShaderEnabled;
    uint16_t VertexMainOffset;
    uint8_t MaximumInputAttribute;
    std::array<uint8_t, 16> InputRegisterByAttribute;
    uint16_t OutputMask;
};

// Facts the single-screen composer measured for a draw of the 2D layer
// (config/interp_flat), not PICA state: the vertex program was run on the
// CPU for every vertex of the draw with row tracking
// (PicaVertexProgramCpuTaint). Bit n of word n / 64 = float uniform row n.
struct Oot3dPicaFlatRowFacts {
    Oot3dPicaFlatRowFacts() noexcept
        : PositionOnly{}, Read{}, Discrete{}, Known(false) {}
    explicit Oot3dPicaFlatRowFacts(Oot3dPicaUninitializedTag) noexcept {}

    // Rows the clip position of every vertex is computed from (the draw's
    // transform, not the rows of one glyph or corner) that feed nothing
    // else: no other output, no address register, no branch condition.
    std::array<uint64_t, 2> PositionOnly;
    // Every row the program read.
    std::array<uint64_t, 2> Read;
    // Rows that reached an address register or a branch condition.
    std::array<uint64_t, 2> Discrete;
    bool Known;
};

struct Oot3dPicaDecodedDrawState {
    Oot3dPicaDecodedDrawState() noexcept
        : VertexInput(),
          Textures{},
          Texture2UsesCoordinate1(false),
          Framebuffer(),
          Viewport(),
          Scissor(),
          CullMode(Oot3dPicaCullMode::KeepAll),
          OutputMerger(),
          ShaderInterface(),
          Topology(Oot3dPicaPrimitiveTopology::TriangleList),
          FlatRows() {}
    explicit Oot3dPicaDecodedDrawState(Oot3dPicaUninitializedTag tag) noexcept
        : VertexInput(tag),
          Framebuffer(tag),
          Viewport(tag),
          Scissor(tag),
          OutputMerger(tag),
          ShaderInterface(tag),
          FlatRows(tag) {}

    Oot3dPicaVertexInputState VertexInput;
    std::array<Oot3dPicaTextureState, 3> Textures;
    bool Texture2UsesCoordinate1;
    Oot3dPicaFramebufferState Framebuffer;
    Oot3dPicaViewportState Viewport;
    Oot3dPicaScissorState Scissor;
    Oot3dPicaCullMode CullMode;
    Oot3dPicaOutputMergerState OutputMerger;
    Oot3dPicaShaderInterfaceState ShaderInterface;
    Oot3dPicaPrimitiveTopology Topology;
    Oot3dPicaFlatRowFacts FlatRows;
};

namespace Oot3dPicaDrawStateDirtyGroup {
inline constexpr uint8_t kViewportScissor = 1U << 0U;   // pages 2, 3
inline constexpr uint8_t kTextures = 1U << 1U;          // page 4
inline constexpr uint8_t kFramebufferOutput = 1U << 2U; // page 8
inline constexpr uint8_t kVertexPage16 = 1U << 3U;      // page 16
inline constexpr uint8_t kVertexPage17 = 1U << 4U;      // page 17
inline constexpr uint8_t kVertexInput = kVertexPage16 | kVertexPage17;
inline constexpr uint8_t kTopology = 1U << 5U;          // page 18
inline constexpr uint8_t kShaderInterface = 1U << 6U;   // page 21
inline constexpr uint8_t kAll = 0x7FU;
} // namespace Oot3dPicaDrawStateDirtyGroup

bool DecodeOot3dPicaDrawState(const std::array<uint32_t, 0x300>& registers,
                              bool indexed,
                              Oot3dPicaDecodedDrawState& state,
                              std::string* error = nullptr);

bool DecodeOot3dPicaDrawState(Fast::Renderer3ds::PicaPagedRegisterView registers,
                              bool indexed,
                              Oot3dPicaDecodedDrawState& state,
                              std::string* error = nullptr);

bool DecodeOot3dPicaDrawState(const Oot3dPicaDrawPacket& packet,
                              Oot3dPicaDecodedDrawState& state,
                              std::string* error = nullptr);

bool DecodeOot3dPicaDrawStatePartial(
    const std::array<uint32_t, 0x300>& registers, bool indexed,
    uint8_t dirtyGroups, Oot3dPicaDecodedDrawState& state,
    std::string* error = nullptr);

bool DecodeOot3dPicaDrawStatePartial(
    Fast::Renderer3ds::PicaPagedRegisterView registers, bool indexed,
    uint8_t dirtyGroups, Oot3dPicaDecodedDrawState& state,
    std::string* error = nullptr);

} // namespace Oot3dNativeGame
