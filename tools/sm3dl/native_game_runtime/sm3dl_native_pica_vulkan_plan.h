#pragma once

#include "oot3d_native_pica_fragment_shader_gen.h"
#include "oot3d_native_pica_program_descriptor.h"
#include "oot3d_native_pica_shader_gen.h"
#include "oot3d_native_pica_submission.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <vector>

#if defined(__ARM_NEON) || defined(__aarch64__)
#include <arm_neon.h>
#elif defined(__SSE2__)
#include <emmintrin.h>
#endif

namespace Oot3dNativeGame {

template <size_t Bytes>
inline bool Oot3dPicaBytesEqualFixed16(const void* a, const void* b) noexcept {
    static_assert(Bytes > 0U && (Bytes % 16U) == 0U);
    const auto* pa = static_cast<const uint8_t*>(a);
    const auto* pb = static_cast<const uint8_t*>(b);
#if defined(__ARM_NEON) || defined(__aarch64__)
    uint8x16_t diff = vdupq_n_u8(0U);
    for (size_t offset = 0; offset < Bytes; offset += 16U) {
        diff = vorrq_u8(diff,
                        veorq_u8(vld1q_u8(pa + offset), vld1q_u8(pb + offset)));
    }
    return vmaxvq_u32(vreinterpretq_u32_u8(diff)) == 0U;
#elif defined(__SSE2__)
    __m128i diff = _mm_setzero_si128();
    for (size_t offset = 0; offset < Bytes; offset += 16U) {
        const __m128i va =
            _mm_loadu_si128(reinterpret_cast<const __m128i*>(pa + offset));
        const __m128i vb =
            _mm_loadu_si128(reinterpret_cast<const __m128i*>(pb + offset));
        diff = _mm_or_si128(diff, _mm_xor_si128(va, vb));
    }
    return _mm_movemask_epi8(_mm_cmpeq_epi8(diff, _mm_setzero_si128())) ==
           0xFFFF;
#else
    return std::memcmp(pa, pb, Bytes) == 0;
#endif
}

// Small inline-storage vector for trivially copyable plan elements (e.g. the
// 16 PICA vertex attributes), avoiding a heap allocation on every draw while
// spilling transparently to std::vector if capacity exceeds InlineCapacity.
template <typename T, size_t InlineCapacity>
class Oot3dPicaSmallTrivialVector {
    static_assert(std::is_trivially_copyable_v<T>);

  public:
    using value_type = T;
    using size_type = size_t;
    using iterator = T*;
    using const_iterator = const T*;

    Oot3dPicaSmallTrivialVector() noexcept : mSize(0U) {}

    Oot3dPicaSmallTrivialVector(const Oot3dPicaSmallTrivialVector& other)
        : mSize(other.mSize) {
        if (other.mHeap != nullptr) {
            mHeap = std::make_unique<std::vector<T>>(*other.mHeap);
        } else {
            for (uint32_t i = 0; i < mSize; ++i) {
                mInline[i] = other.mInline[i];
            }
        }
    }

    Oot3dPicaSmallTrivialVector& operator=(
        const Oot3dPicaSmallTrivialVector& other) {
        if (this == &other) {
            return *this;
        }
        mSize = other.mSize;
        if (other.mHeap != nullptr) {
            if (mHeap != nullptr) {
                *mHeap = *other.mHeap;
            } else {
                mHeap = std::make_unique<std::vector<T>>(*other.mHeap);
            }
        } else {
            mHeap.reset();
            for (uint32_t i = 0; i < mSize; ++i) {
                mInline[i] = other.mInline[i];
            }
        }
        return *this;
    }

    Oot3dPicaSmallTrivialVector(Oot3dPicaSmallTrivialVector&& other) noexcept
        : mSize(other.mSize), mHeap(std::move(other.mHeap)) {
        if (mHeap == nullptr) {
            for (uint32_t i = 0; i < mSize; ++i) {
                mInline[i] = other.mInline[i];
            }
        }
        other.mSize = 0U;
    }

    Oot3dPicaSmallTrivialVector& operator=(
        Oot3dPicaSmallTrivialVector&& other) noexcept {
        if (this == &other) {
            return *this;
        }
        mSize = other.mSize;
        mHeap = std::move(other.mHeap);
        if (mHeap == nullptr) {
            for (uint32_t i = 0; i < mSize; ++i) {
                mInline[i] = other.mInline[i];
            }
        }
        other.mSize = 0U;
        return *this;
    }

    [[nodiscard]] size_t size() const noexcept { return mSize; }
    [[nodiscard]] bool empty() const noexcept { return mSize == 0U; }

    [[nodiscard]] T* data() noexcept {
        return mHeap != nullptr ? mHeap->data() : mInline.data();
    }
    [[nodiscard]] const T* data() const noexcept {
        return mHeap != nullptr ? mHeap->data() : mInline.data();
    }

    [[nodiscard]] iterator begin() noexcept { return data(); }
    [[nodiscard]] iterator end() noexcept { return data() + mSize; }
    [[nodiscard]] const_iterator begin() const noexcept { return data(); }
    [[nodiscard]] const_iterator end() const noexcept { return data() + mSize; }
    [[nodiscard]] const_iterator cbegin() const noexcept { return data(); }
    [[nodiscard]] const_iterator cend() const noexcept { return data() + mSize; }

    [[nodiscard]] T& operator[](size_t index) noexcept { return data()[index]; }
    [[nodiscard]] const T& operator[](size_t index) const noexcept {
        return data()[index];
    }

    void clear() noexcept {
        if (mHeap != nullptr) {
            mHeap->clear();
        }
        mSize = 0U;
    }

    void reserve(size_t count) {
        if (count <= InlineCapacity && mHeap == nullptr) {
            return;
        }
        EnsureHeap().reserve(count);
    }

    void resize(size_t count) {
        if (mHeap == nullptr && count <= InlineCapacity) {
            for (size_t i = mSize; i < count; ++i) {
                mInline[i] = T{};
            }
            mSize = static_cast<uint32_t>(count);
            return;
        }
        auto& heap = EnsureHeap();
        heap.resize(count);
        mSize = static_cast<uint32_t>(count);
    }

    void SetSizeUninitialized(size_t count) {
        if (count <= InlineCapacity) {
            if (mHeap != nullptr) {
                mHeap.reset();
            }
            mSize = static_cast<uint32_t>(count);
            return;
        }
        resize(count);
    }

    void push_back(const T& value) {
        if (mHeap == nullptr && mSize < InlineCapacity) {
            mInline[mSize++] = value;
            return;
        }
        auto& heap = EnsureHeap();
        heap.push_back(value);
        mSize = static_cast<uint32_t>(heap.size());
    }

    template <typename... Args>
    T& emplace_back(Args&&... args) {
        if (mHeap == nullptr && mSize < InlineCapacity) {
            T& slot = mInline[mSize++];
            slot = T(std::forward<Args>(args)...);
            return slot;
        }
        auto& heap = EnsureHeap();
        T& slot = heap.emplace_back(std::forward<Args>(args)...);
        mSize = static_cast<uint32_t>(heap.size());
        return slot;
    }

  private:
    std::vector<T>& EnsureHeap() {
        if (mHeap == nullptr) {
            mHeap = std::make_unique<std::vector<T>>(
                mInline.data(), mInline.data() + mSize);
        }
        return *mHeap;
    }

    std::array<T, InlineCapacity> mInline;
    uint32_t mSize = 0U;
    std::unique_ptr<std::vector<T>> mHeap;
};

enum class Oot3dPicaVertexInputRate : uint8_t {
    PerVertex,
    PerInstance,
};

struct Oot3dPicaVulkanVertexBinding {
    uint8_t Binding = 0;
    uint16_t ByteStride = 0;
    Oot3dPicaVertexInputRate InputRate =
        Oot3dPicaVertexInputRate::PerVertex;
    std::vector<uint8_t> Bytes;
    std::shared_ptr<const std::vector<uint8_t>> SharedBytes;
    uint32_t SourcePhysicalAddress = 0;
    uint64_t ContentVersion = 0;
    bool ContentVersionAvailable = false;

    [[nodiscard]] std::span<const uint8_t> ResolvedBytes() const {
      return SharedBytes != nullptr ? std::span<const uint8_t>(*SharedBytes)
                                    : std::span<const uint8_t>(Bytes);
    }

    std::vector<uint8_t> &MutableBytes() {
      if (SharedBytes != nullptr) {
        Bytes.assign(SharedBytes->begin(), SharedBytes->end());
        SharedBytes.reset();
      }
      ContentVersion = 0;
      ContentVersionAvailable = false;
      return Bytes;
    }
};

struct Oot3dPicaVulkanVertexAttribute {
    uint8_t Location = 0;
    uint8_t Binding = 0;
    Oot3dPicaVertexFormat Format = Oot3dPicaVertexFormat::Float;
    uint8_t ComponentCount = 4;
    uint16_t ByteOffset = 0;
};

struct Oot3dPicaVulkanTextureBinding {
    uint8_t Slot = 0;
    Oot3dPicaTextureState State;
    std::vector<uint8_t> NativeBytes;
    std::shared_ptr<const std::vector<uint8_t>> SharedNativeBytes;
    uint64_t NativeContentHash = 0;
    bool NativeContentHashAvailable = false;
    uint64_t NativeBaseLevelContentHash = 0;
    bool NativeBaseLevelContentHashAvailable = false;
    // Explicit producers of this binding's bytes, carried from the immutable
    // draw snapshot. Empty for an ordinary CPU-owned texture; never derived
    // from a hash or from an absent hash.
    std::vector<Fast::Renderer3ds::PicaTextureCopyReference> CopyReferences;

    [[nodiscard]] std::span<const uint8_t> ResolvedNativeBytes() const {
        return SharedNativeBytes != nullptr
                   ? std::span<const uint8_t>(*SharedNativeBytes)
                   : std::span<const uint8_t>(NativeBytes);
    }
};

bool ResolveOot3dPicaTextureContentIdentity(
    Oot3dPicaVulkanTextureBinding& texture, std::string* error = nullptr);

struct Oot3dPicaDeferredPlanBatch;

// Where a placeholder plan is built later (oot3d_native_pica_deferred_plan.h).
// Immutable once the plan exists; CopyReferences are the producers the built
// plan's textures will reference, readable while the build is pending.
struct Oot3dPicaDeferredPlanSlot {
    Oot3dPicaDeferredPlanBatch* Batch = nullptr;
    uint32_t Index = 0;
    std::vector<Fast::Renderer3ds::PicaTextureCopyReference> CopyReferences;
};

// What a plan keeps of its parametric (uber) program: the key, identity and
// hooks; the source is SharedUberFragmentShaderSource. A whole
// Oot3dPicaGeneratedFragmentShader here carried a 6,112-byte uniform state
// nobody read, copied with every move of every plan (guia 4.8).
struct Oot3dPicaPlanUberFragmentShader {
    uint64_t StateKey = 0;
    Oot3d::Renderer::PicaShaderSourceIdentity SourceIdentity;
    Oot3d::Renderer::PicaShaderHookLayout Hooks;
};

struct Oot3dPicaVulkanDrawPlan {
    Oot3dPicaVulkanDrawPlan() = default;
    explicit Oot3dPicaVulkanDrawPlan(Oot3dPicaUninitializedTag tag)
        : VertexShader(tag), FragmentShader(tag), State(tag) {}
    Oot3dPicaVulkanDrawPlan(const Oot3dPicaVulkanDrawPlan&) = default;
    Oot3dPicaVulkanDrawPlan& operator=(const Oot3dPicaVulkanDrawPlan&) = default;

    Oot3dPicaVulkanDrawPlan(Oot3dPicaVulkanDrawPlan&& other) noexcept
        : SubmissionId(other.SubmissionId),
          CommandListAddress(other.CommandListAddress),
          CommandListOffsetWords(other.CommandListOffsetWords),
          CompositionDomain(other.CompositionDomain),
          Composition(std::move(other.Composition)),
          VertexShader(Oot3dPicaUninitializedTag{}),
          FragmentShader(Oot3dPicaUninitializedTag{}),
          State(other.State),
          Deferred(std::move(other.Deferred)) {
        if (Deferred == nullptr) {
            if (!other.LightBinding.IsDefault()) {
                LightBinding = std::move(other.LightBinding);
            }
            CanonicalIdentity = other.CanonicalIdentity;
            FragmentFeatures = other.FragmentFeatures;
            VertexShader = std::move(other.VertexShader);
            FragmentShader = std::move(other.FragmentShader);
            SharedVertexShaderSource = std::move(other.SharedVertexShaderSource);
            SharedFragmentShaderSource =
                std::move(other.SharedFragmentShaderSource);
            UberFragmentShader = other.UberFragmentShader;
            SharedUberFragmentShaderSource =
                std::move(other.SharedUberFragmentShaderSource);
            VertexBindings = std::move(other.VertexBindings);
            VertexAttributes = std::move(other.VertexAttributes);
            IndexBytes = std::move(other.IndexBytes);
            SharedIndexBytes = std::move(other.SharedIndexBytes);
            IndexPhysicalAddress = other.IndexPhysicalAddress;
            IndexContentVersion = other.IndexContentVersion;
            IndexContentVersionAvailable = other.IndexContentVersionAvailable;
            Indexed = other.Indexed;
            IndicesAre16Bit = other.IndicesAre16Bit;
            BaseVertex = other.BaseVertex;
            VertexCount = other.VertexCount;
            Textures = std::move(other.Textures);
            LightingLuts = std::move(other.LightingLuts);
            GeometryIdentity = other.GeometryIdentity;
            GeometryContentVersion = other.GeometryContentVersion;
            GeometryIdentityAvailable = other.GeometryIdentityAvailable;
        }
    }

    Oot3dPicaVulkanDrawPlan& operator=(Oot3dPicaVulkanDrawPlan&& other) noexcept {
        if (this == &other) {
            return *this;
        }
        SubmissionId = other.SubmissionId;
        CommandListAddress = other.CommandListAddress;
        CommandListOffsetWords = other.CommandListOffsetWords;
        CompositionDomain = other.CompositionDomain;
        Composition = std::move(other.Composition);
        State = other.State;
        if (other.Deferred != nullptr) {
            ReleasePayloads();
            Deferred = std::move(other.Deferred);
            if (!LightBinding.IsDefault()) {
                LightBinding = {};
            }
            CanonicalIdentity = {};
            FragmentFeatures = {};
            VertexShader.StateKey = 0;
            VertexShader.SourceIdentity = {};
            FragmentShader.StateKey = 0;
            FragmentShader.SourceIdentity = {};
            FragmentShader.Hooks = {};
            UberFragmentShader = {};
            IndexPhysicalAddress = 0;
            IndexContentVersion = 0;
            IndexContentVersionAvailable = false;
            Indexed = false;
            IndicesAre16Bit = false;
            BaseVertex = 0;
            VertexCount = 0;
            GeometryIdentity = 0;
            GeometryContentVersion = 0;
            GeometryIdentityAvailable = false;
            return *this;
        }
        MoveResolvedPayloadFrom(std::move(other));
        return *this;
    }

    // Moves all builder-populated fields from `other` while keeping the header
    // fields and decoded State already written by FillDeferredPlan.
    void MoveResolvedPayloadFrom(Oot3dPicaVulkanDrawPlan&& other) noexcept {
        if (!other.LightBinding.IsDefault()) {
            LightBinding = std::move(other.LightBinding);
        } else if (!LightBinding.IsDefault()) {
            LightBinding = {};
        }
        CanonicalIdentity = other.CanonicalIdentity;
        FragmentFeatures = other.FragmentFeatures;
        VertexShader = std::move(other.VertexShader);
        FragmentShader = std::move(other.FragmentShader);
        SharedVertexShaderSource = std::move(other.SharedVertexShaderSource);
        SharedFragmentShaderSource =
            std::move(other.SharedFragmentShaderSource);
        UberFragmentShader = other.UberFragmentShader;
        SharedUberFragmentShaderSource =
            std::move(other.SharedUberFragmentShaderSource);
        VertexBindings = std::move(other.VertexBindings);
        VertexAttributes = std::move(other.VertexAttributes);
        IndexBytes = std::move(other.IndexBytes);
        SharedIndexBytes = std::move(other.SharedIndexBytes);
        IndexPhysicalAddress = other.IndexPhysicalAddress;
        IndexContentVersion = other.IndexContentVersion;
        IndexContentVersionAvailable = other.IndexContentVersionAvailable;
        Indexed = other.Indexed;
        IndicesAre16Bit = other.IndicesAre16Bit;
        BaseVertex = other.BaseVertex;
        VertexCount = other.VertexCount;
        Textures = std::move(other.Textures);
        LightingLuts = std::move(other.LightingLuts);
        GeometryIdentity = other.GeometryIdentity;
        GeometryContentVersion = other.GeometryContentVersion;
        GeometryIdentityAvailable = other.GeometryIdentityAvailable;
        Deferred.reset();
    }

    void ReleasePayloads() noexcept {
        if (LightBinding.ScenePoints != nullptr) LightBinding.ScenePoints.reset();
        if (LightBinding.SceneDirectionals != nullptr) LightBinding.SceneDirectionals.reset();
        if (LightBinding.Water != nullptr) LightBinding.Water.reset();
        if (LightBinding.RoomShadows != nullptr) LightBinding.RoomShadows.reset();
        if (!VertexShader.Source.empty()) VertexShader.Source.clear();
        if (VertexShader.TemporalProgram != nullptr) VertexShader.TemporalProgram.reset();
        if (!FragmentShader.Source.empty()) FragmentShader.Source.clear();
        FragmentShader.Uniforms.ProcTexProgram.Lut.ResetToZero();
        if (SharedVertexShaderSource != nullptr) SharedVertexShaderSource.reset();
        if (SharedFragmentShaderSource != nullptr) SharedFragmentShaderSource.reset();
        if (SharedUberFragmentShaderSource != nullptr) SharedUberFragmentShaderSource.reset();
        if (!VertexBindings.empty()) VertexBindings.clear();
        VertexAttributes.clear();
        if (!IndexBytes.empty()) IndexBytes.clear();
        if (SharedIndexBytes != nullptr) SharedIndexBytes.reset();
        if (!Textures.empty()) Textures.clear();
        if (LightingLuts != nullptr) LightingLuts.reset();
        if (Deferred != nullptr) Deferred.reset();
    }

    uint64_t SubmissionId = 0;
    uint32_t CommandListAddress = 0;
    uint32_t CommandListOffsetWords = 0;
    Oot3dPicaCompositionDomain CompositionDomain =
        Oot3dPicaCompositionDomain::Unknown;
    Oot3dPicaCompositionAttribution Composition;
    Fast::Renderer3ds::PicaNativeLightBinding LightBinding;
    Oot3dPicaCanonicalDrawIdentity CanonicalIdentity;
    Oot3dPicaFragmentFeatureSet FragmentFeatures;
    Oot3dPicaGeneratedVertexShader VertexShader;
    Oot3dPicaGeneratedFragmentShader FragmentShader;
    std::shared_ptr<const std::string> SharedVertexShaderSource;
    std::shared_ptr<const std::string> SharedFragmentShaderSource;
    // The parametric program of the same draw (hybrid preparation); no source
    // when the draw has none or the specialized program is already parametric.
    Oot3dPicaPlanUberFragmentShader UberFragmentShader;
    std::shared_ptr<const std::string> SharedUberFragmentShaderSource;
    Oot3dPicaDecodedDrawState State;
    std::vector<Oot3dPicaVulkanVertexBinding> VertexBindings;
    Oot3dPicaSmallTrivialVector<Oot3dPicaVulkanVertexAttribute, 16> VertexAttributes;
    std::vector<uint8_t> IndexBytes;
    std::shared_ptr<const std::vector<uint8_t>> SharedIndexBytes;
    uint32_t IndexPhysicalAddress = 0;
    uint64_t IndexContentVersion = 0;
    bool IndexContentVersionAvailable = false;
    bool Indexed = false;
    bool IndicesAre16Bit = false;
    int32_t BaseVertex = 0;
    uint32_t VertexCount = 0;
    std::vector<Oot3dPicaVulkanTextureBinding> Textures;
    std::shared_ptr<const Oot3dPicaLightingLutState> LightingLuts;
    uint64_t GeometryIdentity = 0;
    uint64_t GeometryContentVersion = 0;
    bool GeometryIdentityAvailable = false;
    // Set on a placeholder whose build is deferred: only SubmissionId, the
    // command-list fields, the composition fields and State are valid until
    // ResolveOot3dPicaDeferredDrawPlan replaces it with the built plan.
    std::shared_ptr<const Oot3dPicaDeferredPlanSlot> Deferred;

    [[nodiscard]]

    std::span<const uint8_t> ResolvedIndexBytes() const {
      return SharedIndexBytes != nullptr
                 ? std::span<const uint8_t>(*SharedIndexBytes)
                 : std::span<const uint8_t>(IndexBytes);
    }

    std::string_view ResolvedVertexShaderSource() const {
      return SharedVertexShaderSource != nullptr
                 ? std::string_view(*SharedVertexShaderSource)
                 : std::string_view(VertexShader.Source);
    }

    std::string_view ResolvedFragmentShaderSource() const {
        return SharedFragmentShaderSource != nullptr
                   ? std::string_view(*SharedFragmentShaderSource)
                   : std::string_view(FragmentShader.Source);
    }
};

struct Oot3dPicaVulkanDrawOverrides {
    const Oot3dPicaVertexUniformState* VertexUniforms = nullptr;
    const Oot3dPicaFragmentUniformState* FragmentUniforms = nullptr;
    const Fast::Renderer3ds::PicaNativeLightBinding* LightBinding = nullptr;
    const Oot3dPicaViewportState* Viewport = nullptr;
    const std::array<float, 4>* BlendConstantColor = nullptr;
    const std::vector<Oot3dPicaVulkanVertexBinding>* VertexBindings = nullptr;
    // The depth-only copy of the draw (PicaDrawView::DepthOnly).
    bool DepthOnly = false;
};

struct Oot3dPicaVulkanCachedShaderSource {
    std::shared_ptr<const std::string> Source;
    Oot3d::Renderer::PicaShaderSourceIdentity Identity;
};

struct Oot3dPicaVulkanVertexStructuralStateKey {
    Oot3dPicaVulkanVertexStructuralStateKey() = default;
    explicit Oot3dPicaVulkanVertexStructuralStateKey(
        Oot3dPicaUninitializedTag) noexcept {}

    uint64_t VertexProgramMutationIdentity = 0;
    uint64_t VertexSwizzleMutationIdentity = 0;
    uint64_t GeometryProgramMutationIdentity = 0;
    uint64_t GeometrySwizzleMutationIdentity = 0;
    size_t VertexProgramWordCount = 0;
    size_t VertexSwizzleWordCount = 0;
    size_t GeometryProgramWordCount = 0;
    size_t GeometrySwizzleWordCount = 0;
    // 0x04f..0x056 plus shader-mode/input-map registers 0x229,
    // 0x2b9, 0x2ba and 0x2bd, plus decoded InputRegisterByAttribute
    // (0x2bb..0x2bc). These are the complete non-bytecode inputs
    // used by the canonical vertex-program identity.
    std::array<uint32_t, 12> InterfaceWords{};
    std::array<uint8_t, 16> InputRegisterByAttribute{};

    bool operator==(
        const Oot3dPicaVulkanVertexStructuralStateKey& other) const noexcept {
        static_assert(sizeof(Oot3dPicaVulkanVertexStructuralStateKey) == 128U);
        return VertexProgramMutationIdentity ==
                   other.VertexProgramMutationIdentity &&
               Oot3dPicaBytesEqualFixed16<128U>(this, &other);
    }
};

struct Oot3dPicaVulkanVertexStructuralStateKeyHash {
    size_t operator()(
        const Oot3dPicaVulkanVertexStructuralStateKey& key) const noexcept {
        static_assert(sizeof(Oot3dPicaVulkanVertexStructuralStateKey) == 128U);
        uint64_t words[16];
        std::memcpy(words, &key, sizeof(words));
        constexpr uint64_t kMul = 0x9E3779B97F4A7C15ULL;
        uint64_t h0 = 0x243F6A8885A308D3ULL;
        uint64_t h1 = 0x13198A2E03707344ULL;
        uint64_t h2 = 0xA4093822299F31D0ULL;
        uint64_t h3 = 0x082EFA98EC4E6C89ULL;
        for (size_t i = 0; i < 16U; i += 4U) {
            h0 = (h0 ^ words[i + 0U]) * kMul;
            h1 = (h1 ^ words[i + 1U]) * kMul;
            h2 = (h2 ^ words[i + 2U]) * kMul;
            h3 = (h3 ^ words[i + 3U]) * kMul;
        }
        uint64_t h = (h0 ^ (h1 >> 17U)) ^ (h2 * 0xBF58476D1CE4E5B9ULL) ^
                     (h3 * 0x94D049BB133111EBULL);
        h ^= h >> 30U;
        h *= 0xBF58476D1CE4E5B9ULL;
        h ^= h >> 27U;
        return static_cast<size_t>(h);
    }
};

struct Oot3dPicaVulkanCachedVertexStructuralState {
    uint64_t ShaderStateKey = 0;
    uint64_t CanonicalProgramId = 0;
    bool HasSource = false;
    bool ParametricVertex = false;
    std::shared_ptr<const std::string> Source;
    Oot3d::Renderer::PicaShaderSourceIdentity Identity;
    std::shared_ptr<const Oot3dPicaTemporalVertexProgram> TemporalProgram;
};

struct Oot3dPicaVulkanCachedUberFragment {
    bool Available = false;
    uint64_t StateKey = 0;
    std::shared_ptr<const std::string> Source;
    Oot3d::Renderer::PicaShaderSourceIdentity Identity;
    Oot3d::Renderer::PicaShaderHookLayout Hooks;
};

struct Oot3dPicaVulkanFragmentStructuralStateKey {
    Oot3dPicaVulkanFragmentStructuralStateKey() = default;
    explicit Oot3dPicaVulkanFragmentStructuralStateKey(
        Oot3dPicaUninitializedTag) noexcept {}

    // Bit-packed non-register structural inputs:
    //   bit 0      : Texture2UsesCoordinate1
    //   bits 1..3  : Textures[0..2].Enabled
    //   bits 4..15 : Textures[0..2].Type (4 bits each)
    //   bit 16     : Oot3dPicaFragmentDepthIsRasterDepth(state, Specialized)
    //   bit 17     : Oot3dPicaFragmentDepthIsRasterDepth(state, TevMode)
    //   bits 18..19: TevMode
    //   bit 20     : FragmentFastMath
    //   bit 21     : UberFragments
    //   bit 22     : HasValidLightingLuts
    uint32_t StateFlags = 0;
    uint32_t Reg080 = 0;
    uint32_t Reg08F = 0;
    uint32_t Reg0E0 = 0;
    uint32_t Reg100Low = 0;
    uint32_t Reg104Mask = 0;
    // 6 TEV stages x 4 words (base, base+1, base+2, base+4).
    std::array<uint32_t, 24> TevWords{};
    // Structural lighting registers (0x1C2, 0x1C3, 0x1C4, 0x1C6, 0x1D0, 0x1D1,
    // 0x1D2, 0x1D9 and light[0..7] config 0x149 + light*0x10).
    std::array<uint32_t, 16> LightingWords{};
    // Procedural texture control registers 0x0A8..0x0AF.
    std::array<uint32_t, 8> ProcTexWords{};
    // Mutation identities of the 5 ProcTex LUTs when (Reg080 & (1<<10)) != 0.
    std::array<uint64_t, 5> ProcTexLutIdentities{};

    bool operator==(
        const Oot3dPicaVulkanFragmentStructuralStateKey& other) const noexcept {
        static_assert(sizeof(Oot3dPicaVulkanFragmentStructuralStateKey) == 256U);
        static_assert(
            offsetof(Oot3dPicaVulkanFragmentStructuralStateKey, Reg08F) == 8U);
        static_assert(
            offsetof(Oot3dPicaVulkanFragmentStructuralStateKey,
                     ProcTexLutIdentities) == 216U);
        if (StateFlags != other.StateFlags || Reg080 != other.Reg080) {
            return false;
        }
        if ((Reg080 & (1U << 10U)) != 0U) {
            return Oot3dPicaBytesEqualFixed16<256U>(this, &other);
        }
        return Oot3dPicaBytesEqualFixed16<208U>(&Reg08F, &other.Reg08F);
    }
};

struct Oot3dPicaVulkanFragmentStructuralStateKeyHash {
    size_t operator()(
        const Oot3dPicaVulkanFragmentStructuralStateKey& key) const noexcept {
        static_assert(sizeof(Oot3dPicaVulkanFragmentStructuralStateKey) == 256U);
        static_assert(
            offsetof(Oot3dPicaVulkanFragmentStructuralStateKey,
                     ProcTexLutIdentities) == 216U);
        uint64_t words[27];
        std::memcpy(words, &key, sizeof(words));
        constexpr uint64_t kMul = 0x9E3779B97F4A7C15ULL;
        uint64_t h0 = 0x243F6A8885A308D3ULL;
        uint64_t h1 = 0x13198A2E03707344ULL;
        uint64_t h2 = 0xA4093822299F31D0ULL;
        uint64_t h3 = 0x082EFA98EC4E6C89ULL;
        for (size_t i = 0; i < 24U; i += 4U) {
            h0 = (h0 ^ words[i + 0U]) * kMul;
            h1 = (h1 ^ words[i + 1U]) * kMul;
            h2 = (h2 ^ words[i + 2U]) * kMul;
            h3 = (h3 ^ words[i + 3U]) * kMul;
        }
        h0 = (h0 ^ words[24U]) * kMul;
        h1 = (h1 ^ words[25U]) * kMul;
        h2 = (h2 ^ words[26U]) * kMul;
        if ((key.Reg080 & (1U << 10U)) != 0U) {
            h3 = (h3 ^ key.ProcTexLutIdentities[0]) * kMul;
            h0 = (h0 ^ key.ProcTexLutIdentities[1]) * kMul;
            h1 = (h1 ^ key.ProcTexLutIdentities[2]) * kMul;
            h2 = (h2 ^ key.ProcTexLutIdentities[3]) * kMul;
            h3 = (h3 ^ key.ProcTexLutIdentities[4]) * kMul;
        }
        uint64_t h = (h0 ^ (h1 >> 17U)) ^ (h2 * 0xBF58476D1CE4E5B9ULL) ^
                     (h3 * 0x94D049BB133111EBULL);
        h ^= h >> 30U;
        h *= 0xBF58476D1CE4E5B9ULL;
        h ^= h >> 27U;
        return static_cast<size_t>(h);
    }
};

struct Oot3dPicaVulkanCachedFragmentStructuralState {
    uint64_t CanonicalProgramId = 0;
    uint64_t ShaderStateKey = 0;
    uint64_t FragmentCacheKey = 0;
    uint64_t ProgramRevision = 0;
    Oot3dPicaFragmentFeatureSet Features;
    Fast::Renderer3ds::PicaTevProgram TevProgram;
    Fast::Renderer3ds::PicaLightingProgram LightingProgram;
    bool HasSource = false;
    std::shared_ptr<const std::string> Source;
    Oot3d::Renderer::PicaShaderSourceIdentity Identity;
    Oot3d::Renderer::PicaShaderHookLayout Hooks;
    bool HasUber = false;
    Oot3dPicaVulkanCachedUberFragment Uber;
};

template <typename Entry, size_t Slots>
struct Oot3dPicaNonCopyingL1Table {
    std::array<Entry*, Slots> Entries{};

    Oot3dPicaNonCopyingL1Table() = default;
    Oot3dPicaNonCopyingL1Table(const Oot3dPicaNonCopyingL1Table&) noexcept {}
    Oot3dPicaNonCopyingL1Table(Oot3dPicaNonCopyingL1Table&&) noexcept {}
    Oot3dPicaNonCopyingL1Table& operator=(
        const Oot3dPicaNonCopyingL1Table&) noexcept {
        Entries.fill(nullptr);
        return *this;
    }
    Oot3dPicaNonCopyingL1Table& operator=(
        Oot3dPicaNonCopyingL1Table&&) noexcept {
        Entries.fill(nullptr);
        return *this;
    }

    void Clear() noexcept { Entries.fill(nullptr); }
    Entry*& operator[](size_t index) noexcept { return Entries[index]; }
};

struct Oot3dPicaVulkanCachedRasterState {
    struct LoaderWords {
        uint64_t Lo = 0U;
        uint64_t Hi = 0U;
    };
    struct PipelineEntry {
        uint64_t VertexProgramId = 0U;
        uint64_t FragmentProgramId = 0U;
        uint64_t PipelineId = 0U;
    };
    bool Valid = false;
    uint8_t NextPipeline = 0U;
    uint16_t NonZeroLoaderMask = 0U;
    uint64_t Scalar0 = 0U;
    uint64_t Scalar1 = 0U;
    uint64_t Scalar2 = 0U;
    std::array<uint64_t, 4> Regs100To107{};
    // All 16 Oot3dPicaVertexAttributeState entries packed as 6x64-bit words.
    std::array<uint64_t, 6> Attributes{};
    std::array<LoaderWords, 12> Loaders{};
    uint64_t RasterStateId = 0U;
    std::array<PipelineEntry, 4> Pipelines{};
};

struct Oot3dPicaVulkanCachedGeometryIdentity {
    struct BindingKey {
        uint8_t Binding = 0U;
        Oot3dPicaVertexInputRate InputRate = Oot3dPicaVertexInputRate::PerVertex;
        uint16_t ByteStride = 0U;
        uint32_t SourcePhysicalAddress = 0U;
        size_t ByteSize = 0U;
        bool operator==(const BindingKey&) const = default;
    };
    bool Valid = false;
    bool Indexed = false;
    bool IndicesAre16Bit = false;
    uint8_t Topology = 0U;
    uint8_t BindingCount = 0U;
    int32_t BaseVertex = 0;
    uint32_t VertexCount = 0U;
    uint32_t IndexPhysicalAddress = 0U;
    size_t IndexByteSize = 0U;
    std::array<BindingKey, 4> Bindings{};
    std::array<Oot3dPicaVulkanVertexAttribute, 16> Attributes{};
    uint64_t GeometryIdentity = 0U;
    bool LastVersionValid = false;
    bool LastVersionAvailable = false;
    bool LastIndexVersionAvailable = false;
    uint8_t LastBindingVersionAvailMask = 0U;
    uint64_t LastIndexContentVersion = 0U;
    std::array<uint64_t, 4> LastBindingContentVersions{};
    uint64_t LastGeometryContentVersion = 0U;
};

struct Oot3dPicaVulkanCachedFixedBinding {
    uint8_t Size = 0U;
    std::array<uint8_t, 64> Bytes{};
    uint64_t Hash = 0U;
    std::shared_ptr<const std::vector<uint8_t>> SharedBytes;
};

struct Oot3dPicaVulkanShaderSourceCache {
    static constexpr size_t kStructuralL1Slots = 64U;
    static constexpr size_t kRasterCacheSlots = 64U;
    static constexpr size_t kGeometryIdentityCacheSlots = 64U;
    using VertexStructuralMap = std::unordered_map<
        Oot3dPicaVulkanVertexStructuralStateKey,
        Oot3dPicaVulkanCachedVertexStructuralState,
        Oot3dPicaVulkanVertexStructuralStateKeyHash>;
    using FragmentStructuralMap = std::unordered_map<
        Oot3dPicaVulkanFragmentStructuralStateKey,
        Oot3dPicaVulkanCachedFragmentStructuralState,
        Oot3dPicaVulkanFragmentStructuralStateKeyHash>;

    Oot3dPicaTevMode TevMode = Oot3dPicaTevMode::Specialized;
    // Generate each specialized fragment program's parametric pair. The
    // specialized state key determines every input of the parametric program.
    bool UberFragments = false;
    std::unordered_map<uint64_t, Oot3dPicaVulkanCachedUberFragment>
        UberFragmentsBySpecializedKey;
    std::unordered_map<uint64_t, Oot3dPicaVulkanCachedShaderSource>
        VertexSources;
    std::unordered_map<uint64_t, Oot3dPicaVulkanCachedShaderSource>
        FragmentSources;
    std::unordered_map<
        uint64_t,
        std::shared_ptr<const Oot3dPicaTemporalVertexProgram>>
        VertexTemporalPrograms;
    std::unordered_map<uint64_t, Oot3d::Renderer::PicaShaderHookLayout>
        FragmentHooks;
    // Exact key equality makes the shortcut collision-safe; the public
    // deterministic FNV identities remain unchanged even if the host hash
    // function collides.
    VertexStructuralMap VertexStructuralStates;
    FragmentStructuralMap FragmentStructuralStates;
    Oot3dPicaNonCopyingL1Table<VertexStructuralMap::value_type, kStructuralL1Slots>
        VertexStructuralL1;
    Oot3dPicaNonCopyingL1Table<FragmentStructuralMap::value_type, kStructuralL1Slots>
        FragmentStructuralL1;
    std::array<Oot3dPicaVulkanCachedRasterState, kRasterCacheSlots>
        RasterStateCache{};
    std::array<Oot3dPicaVulkanCachedGeometryIdentity, kGeometryIdentityCacheSlots>
        GeometryIdentityCache{};
    // Fixed (default attribute) bindings by content hash. The defaults barely
    // change, so a warm build shares these bytes instead of allocating them:
    // the console's malloc has one lock for every thread.
    std::unordered_map<uint64_t, std::shared_ptr<const std::vector<uint8_t>>>
        FixedBindingBytes;
    std::array<Oot3dPicaVulkanCachedFixedBinding, 4> CustomFixedBindingL1{};
    size_t CustomFixedBindingNext = 0U;
    std::shared_ptr<const std::vector<uint8_t>> DefaultFixedBindingBytes;
    uint64_t VertexHits = 0;
    uint64_t VertexMisses = 0;
    uint64_t FragmentHits = 0;
    uint64_t FragmentMisses = 0;
};

struct Oot3dPicaVertexSemanticLocations {
    uint8_t Position = 0xff;
    uint8_t TexCoord0 = 0xff;
};

// CMB SEPD/VATR stores position first and UV0 after the optional normal and
// color streams. Resolve those asset semantics through the live PICA
// attribute-to-input map instead of assuming fixed shader input locations.
inline Oot3dPicaVertexSemanticLocations ResolveOot3dCmbVertexSemanticLocations(
    const Oot3dPicaDecodedDrawState& state) noexcept {
    Oot3dPicaVertexSemanticLocations result;
    const auto& vertex = state.VertexInput;
    if (vertex.AttributeCount == 0U ||
        vertex.Attributes[0].ComponentCount < 3U) {
        return result;
    }

    const uint8_t position =
        state.ShaderInterface.InputRegisterByAttribute[0];
    if (position >= 16U) {
        return result;
    }
    result.Position = position;

    // UV0 is the first two-component CMB stream following position. Normal
    // and color have three and four components respectively; later
    // two-component streams are secondary UVs.
    for (uint8_t attribute = 1U; attribute < vertex.AttributeCount;
         ++attribute) {
        if (vertex.Attributes[attribute].ComponentCount != 2U) {
            continue;
        }
        const uint8_t location =
            state.ShaderInterface.InputRegisterByAttribute[attribute];
        if (location < 16U) {
            result.TexCoord0 = location;
        }
        break;
    }
    return result;
}

bool BuildOot3dPicaVulkanDrawPlan(
    const Oot3dPicaDrawSubmission& submission,
    Oot3dPicaVulkanDrawPlan& plan,
    std::string* error = nullptr,
    Oot3dPicaVulkanShaderSourceCache* shaderCache = nullptr);

bool BuildOot3dPicaVulkanDrawPlanAndConsumeResources(
    Oot3dPicaDrawSubmission& submission,
    Oot3dPicaVulkanDrawPlan& plan,
    std::string* error = nullptr,
    Oot3dPicaVulkanShaderSourceCache* shaderCache = nullptr);

// Same as BuildOot3dPicaVulkanDrawPlanAndConsumeResources, except header
// fields (SubmissionId, CommandList*, Composition*) and decoded State are left
// untouched on `plan` (already copied into deferred placeholders by
// FillDeferredPlan, or never read from worker scratch slots).
bool BuildOot3dPicaVulkanDrawPlanAndConsumeResourcesKeepingState(
    Oot3dPicaDrawSubmission& submission,
    Oot3dPicaVulkanDrawPlan& plan,
    std::string* error = nullptr,
    Oot3dPicaVulkanShaderSourceCache* shaderCache = nullptr);

// A plan restored from a visual savestate keeps its specialized program but
// not its register packet. Its always-available pair is the parametric
// program of its structural configuration (which the decisions of the
// specialized program drive like any other). Plans without typed fragment
// features (old savestates) or with a shadow-producing output keep no pair.
void AttachOot3dPicaRestoredUberFragment(Oot3dPicaVulkanDrawPlan& plan);

// Offline pipeline metadata only. Shares the exact live vertex-layout planner;
// no texture/index/vertex payload is needed or fabricated. Not a drawable plan.
bool BuildOot3dPicaVulkanPipelinePlan(
    const Oot3dPicaDrawSubmission& submission,
    Oot3dPicaVulkanDrawPlan& plan,
    std::string* error = nullptr,
    Oot3dPicaVulkanShaderSourceCache* shaderCache = nullptr);

} // namespace Oot3dNativeGame
