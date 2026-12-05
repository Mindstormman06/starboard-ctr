#include "sm3dl_pica_service.h"

#include <array>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace Sm3dlNativeGame {

Sm3dlSm3dlPicaServiceBackend::Sm3dlSm3dlPicaServiceBackend(
    Sm3dlNativePicaFrontend& frontend,
    Sm3dlSm3dlPicaHostCallbacks callbacks)
    : mFrontend(frontend), mCallbacks(std::move(callbacks)) {}

Sm3dlModuleStatusV1 Sm3dlSm3dlPicaServiceBackend::WriteRegisters(
    std::uint32_t base, std::span<const std::uint32_t> values,
    std::span<const std::uint32_t> masks) {
    mLastError.clear();
    const bool accepted =
        masks.empty()
            ? mFrontend.WriteHardwareRegisters(base, values, &mLastError)
            : mFrontend.WriteHardwareRegistersWithMask(base, values, masks,
                                                       &mLastError);
    return accepted ? SM3DL_MODULE_OK_V1 : SM3DL_MODULE_HOST_ERROR_V1;
}

Sm3dlModuleStatusV1 Sm3dlSm3dlPicaServiceBackend::SubmitGspCommand(
    std::uint64_t, std::uint32_t control,
    const std::array<std::uint32_t, 7>& parameters,
    std::span<const std::uint32_t> commandWords,
    std::uint64_t* submissionId, Sm3dlPicaSubmissionFlagsV1* flags) {
    if (submissionId == nullptr || flags == nullptr) {
        return SM3DL_MODULE_INVALID_ARGUMENT_V1;
    }
    if (static_cast<bool>(mCallbacks.BeginSubmissionMemoryAccess) !=
        static_cast<bool>(mCallbacks.EndSubmissionMemoryAccess)) {
        return SM3DL_MODULE_INVALID_ARGUMENT_V1;
    }
    if (mCallbacks.BeginSubmissionMemoryAccess) {
        const Sm3dlModuleStatusV1 beginStatus =
            mCallbacks.BeginSubmissionMemoryAccess();
        if (beginStatus != SM3DL_MODULE_OK_V1) {
            return beginStatus;
        }
    }
    Sm3dlGspCommandPacket packet;
    packet.Control = control;
    packet.Parameters = parameters;
    bool displayTransferDeferred = false;
    bool memoryFillDeferred = false;
    bool displayTransferCpuCopySuppressed = false;
    mLastError.clear();
    const bool accepted = mFrontend.SubmitGspCommand(
            packet, commandWords, &mLastError, &displayTransferDeferred,
            &memoryFillDeferred, &displayTransferCpuCopySuppressed);
    Sm3dlModuleStatusV1 endStatus = SM3DL_MODULE_OK_V1;
    if (mCallbacks.EndSubmissionMemoryAccess) {
        endStatus = mCallbacks.EndSubmissionMemoryAccess();
    }
    if (!accepted) {
        return SM3DL_MODULE_HOST_ERROR_V1;
    }
    if (endStatus != SM3DL_MODULE_OK_V1) {
        return endStatus;
    }
    *submissionId = mNextSubmissionId++;
    mLastSubmissionId = *submissionId;
    *flags = 0U;
    if (displayTransferDeferred) {
        *flags |= SM3DL_PICA_DISPLAY_TRANSFER_DEFERRED_V1;
    }
    if (memoryFillDeferred) {
        *flags |= SM3DL_PICA_MEMORY_FILL_DEFERRED_V1;
    }
    if (displayTransferCpuCopySuppressed) {
        *flags |= SM3DL_PICA_DISPLAY_TRANSFER_CPU_COPY_SUPPRESSED_V1;
    }
    return SM3DL_MODULE_OK_V1;
}

Sm3dlModuleStatusV1 Sm3dlSm3dlPicaServiceBackend::SetFramebuffer(
    const sm3dl::module::PicaFramebufferV1& framebuffer) {
    return mCallbacks.SetFramebuffer
               ? mCallbacks.SetFramebuffer(framebuffer)
               : SM3DL_MODULE_OPERATION_NOT_SUPPORTED_V1;
}

Sm3dlModuleStatusV1
Sm3dlSm3dlPicaServiceBackend::SetLcdForceBlack(bool forceBlack) {
    return mCallbacks.SetLcdForceBlack
               ? mCallbacks.SetLcdForceBlack(forceBlack)
               : SM3DL_MODULE_OPERATION_NOT_SUPPORTED_V1;
}

Sm3dlModuleStatusV1 Sm3dlSm3dlPicaServiceBackend::TakeInterrupts(
    std::vector<std::uint8_t>* interrupts) {
    if (interrupts == nullptr) {
        return SM3DL_MODULE_INVALID_ARGUMENT_V1;
    }
    interrupts->clear();
    for (const Sm3dlPicaInterruptId interrupt :
         mFrontend.TakePendingInterrupts()) {
        interrupts->push_back(static_cast<std::uint8_t>(interrupt));
    }
    {
        std::lock_guard lock(mCompletedInterruptMutex);
        for (const Sm3dlPicaInterruptId interrupt : mCompletedInterrupts) {
            interrupts->push_back(static_cast<std::uint8_t>(interrupt));
        }
        mCompletedInterrupts.clear();
    }
    return SM3DL_MODULE_OK_V1;
}

Sm3dlModuleStatusV1 Sm3dlSm3dlPicaServiceBackend::Flush(
    std::uint64_t frameSequence, std::uint64_t* completedSubmissionId) {
    if (completedSubmissionId == nullptr) {
        return SM3DL_MODULE_INVALID_ARGUMENT_V1;
    }
    if (mCallbacks.Flush) {
        return mCallbacks.Flush(frameSequence, completedSubmissionId);
    }
    *completedSubmissionId = mLastSubmissionId;
    return SM3DL_MODULE_OK_V1;
}

void Sm3dlSm3dlPicaServiceBackend::PublishCompletedInterrupt(
    Sm3dlPicaInterruptId interrupt) {
    std::lock_guard lock(mCompletedInterruptMutex);
    mCompletedInterrupts.push_back(interrupt);
}

const std::string&
Sm3dlSm3dlPicaServiceBackend::LastError() const noexcept {
    return mLastError;
}

} // namespace Sm3dlNativeGame
