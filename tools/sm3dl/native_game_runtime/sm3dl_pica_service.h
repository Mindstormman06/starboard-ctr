#pragma once

#include "sm3dl_native_pica_frontend.h"
#include "sm3dl/pica_service_adapter.h"

#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace Sm3dlNativeGame {

struct Sm3dlSm3dlPicaHostCallbacks {
    std::function<Sm3dlModuleStatusV1()> BeginSubmissionMemoryAccess;
    std::function<Sm3dlModuleStatusV1()> EndSubmissionMemoryAccess;
    std::function<Sm3dlModuleStatusV1(
        const sm3dl::module::PicaFramebufferV1&)>
        SetFramebuffer;
    std::function<Sm3dlModuleStatusV1(bool)> SetLcdForceBlack;
    std::function<Sm3dlModuleStatusV1(std::uint64_t, std::uint64_t*)> Flush;
};

class Sm3dlSm3dlPicaServiceBackend final
    : public sm3dl::module::PicaServiceBackendV1 {
  public:
    explicit Sm3dlSm3dlPicaServiceBackend(
        Sm3dlNativePicaFrontend& frontend,
        Sm3dlSm3dlPicaHostCallbacks callbacks = {});

    Sm3dlModuleStatusV1 WriteRegisters(
        std::uint32_t base, std::span<const std::uint32_t> values,
        std::span<const std::uint32_t> masks) override;
    Sm3dlModuleStatusV1 SubmitGspCommand(
        std::uint64_t frameSequence, std::uint32_t control,
        const std::array<std::uint32_t, 7>& parameters,
        std::span<const std::uint32_t> commandWords,
        std::uint64_t* submissionId,
        Sm3dlPicaSubmissionFlagsV1* flags) override;
    Sm3dlModuleStatusV1 SetFramebuffer(
        const sm3dl::module::PicaFramebufferV1& framebuffer) override;
    Sm3dlModuleStatusV1 SetLcdForceBlack(bool forceBlack) override;
    Sm3dlModuleStatusV1 TakeInterrupts(
        std::vector<std::uint8_t>* interrupts) override;
    Sm3dlModuleStatusV1 Flush(
        std::uint64_t frameSequence,
        std::uint64_t* completedSubmissionId) override;

    void PublishCompletedInterrupt(Sm3dlPicaInterruptId interrupt);

    const std::string& LastError() const noexcept;

  private:
    Sm3dlNativePicaFrontend& mFrontend;
    Sm3dlSm3dlPicaHostCallbacks mCallbacks;
    std::string mLastError;
    std::uint64_t mNextSubmissionId = 1U;
    std::uint64_t mLastSubmissionId = 0U;
    std::mutex mCompletedInterruptMutex;
    std::vector<Sm3dlPicaInterruptId> mCompletedInterrupts;
};

} // namespace Sm3dlNativeGame
