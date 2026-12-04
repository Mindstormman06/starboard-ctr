#pragma once

#include "sm3dl_native_pica_submission.h"
#include "sm3dl_native_pica_vulkan_plan.h"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string_view>
#include <unordered_set>

#include <nlohmann/json_fwd.hpp>

namespace Sm3dlNativeGame {

inline constexpr std::string_view kSm3dlPicaSemanticTraceFormat =
    "sm3dl_pica_semantic_trace_v1";

class Sm3dlPicaSemanticTraceWriter {
  public:
    explicit Sm3dlPicaSemanticTraceWriter(
        const std::filesystem::path& outputPath);
    ~Sm3dlPicaSemanticTraceWriter();

    Sm3dlPicaSemanticTraceWriter(const Sm3dlPicaSemanticTraceWriter&) = delete;
    Sm3dlPicaSemanticTraceWriter& operator=(
        const Sm3dlPicaSemanticTraceWriter&) = delete;

    bool Enabled() const noexcept;
    const std::filesystem::path& OutputPath() const noexcept;

    void BeginSession(std::string_view renderer,
                      std::string_view gameplayTiming,
                      std::string_view uiProfile);
    void RecordMemoryFill(
        uint64_t presentationFrame, uint32_t guestFrame,
        const Sm3dlPicaMemoryFillSubmission& fill);
    void RecordDisplayTransfer(
        uint64_t presentationFrame, uint32_t guestFrame,
        const Sm3dlPicaDisplayTransferSubmission& transfer,
        bool selectedForTopAtSubmission,
        bool topScreenBackdropSuppressionActive);
    void RecordDraw(uint64_t presentationFrame, uint32_t guestFrame,
                    const Sm3dlPicaDrawSubmission& submission,
                    const Sm3dlPicaVulkanDrawPlan& plan,
                    bool suppressed, bool usesCommonBackground,
                    bool opaqueTargetInitialization);
    void RecordPresentationSelection(
        uint64_t presentationFrame, uint32_t guestFrame,
        bool lcdForceBlack, std::optional<uint32_t> topAddressLeft,
        std::optional<uint32_t> topAddressRight,
        const Sm3dlPicaDisplayTransferSubmission* selectedTransfer);
    void RecordFrameBoundary(uint64_t presentationFrame,
                             uint32_t guestFrame,
                             bool guestAdvanced);
    void Finish();

  private:
    void WriteEvent(nlohmann::json event);

    std::filesystem::path mOutputPath;
    std::ofstream mStream;
    uint64_t mNextEventId = 1;
    bool mSessionStarted = false;
    bool mFinished = false;
    std::unordered_set<uint64_t> mWrittenVertexSources;
    std::unordered_set<uint64_t> mWrittenFragmentSources;
};

} // namespace Sm3dlNativeGame
