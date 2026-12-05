#include "sm3dl_pica_client_bridge.h"

#include <string>

namespace Sm3dlNativeGame {

Sm3dlSm3dlPicaClientBridge::Sm3dlSm3dlPicaClientBridge(
    sm3dl::module::PicaServiceClientV1 &client)
    : mClient(client) {}

bool Sm3dlSm3dlPicaClientBridge::Complete(Sm3dlModuleStatusV1 status,
                                             const char *operation,
                                             std::string *error) {
  if (status == SM3DL_MODULE_OK_V1) {
    return true;
  }
  if (error != nullptr) {
    *error = std::string(operation) +
             " failed across the Sm3dl PICA service (status " +
             std::to_string(status) + ")";
  }
  return false;
}

bool Sm3dlSm3dlPicaClientBridge::WriteHardwareRegisters(
    uint32_t base, std::span<const uint32_t> values,
    std::span<const uint32_t> masks, std::string *error) {
  return Complete(mClient.WriteRegisters(base, values, masks),
                  "WriteHardwareRegisters", error);
}

bool Sm3dlSm3dlPicaClientBridge::SubmitGspCommand(
    uint32_t control, const std::array<uint32_t, 7> &parameters,
    std::span<const uint32_t> commandWords,
    NativeA32CtrPicaSubmissionResult *result, std::string *error) {
  if (result == nullptr) {
    if (error != nullptr) {
      *error = "SubmitGspCommand result is null";
    }
    return false;
  }
  sm3dl::module::PicaSubmissionResultV1 serviceResult;
  const Sm3dlModuleStatusV1 status = mClient.SubmitGspCommand(
      ++mSubmissionSequence, control, parameters, commandWords, &serviceResult);
  if (!Complete(status, "SubmitGspCommand", error)) {
    return false;
  }
  result->DisplayTransferDeferredToGpu =
      (serviceResult.flags & SM3DL_PICA_DISPLAY_TRANSFER_DEFERRED_V1) != 0U;
  result->MemoryFillDeferredToGpu =
      (serviceResult.flags & SM3DL_PICA_MEMORY_FILL_DEFERRED_V1) != 0U;
  result->DisplayTransferCpuCopySuppressed =
      (serviceResult.flags &
       SM3DL_PICA_DISPLAY_TRANSFER_CPU_COPY_SUPPRESSED_V1) != 0U;
  return true;
}

bool Sm3dlSm3dlPicaClientBridge::SetFramebuffer(
    const NativeA32CtrPicaFramebuffer &framebuffer, std::string *error) {
  return Complete(
      mClient.SetFramebuffer(framebuffer.Screen, framebuffer.ActiveBuffer,
                             framebuffer.AddressLeft, framebuffer.AddressRight,
                             framebuffer.Stride, framebuffer.Format,
                             framebuffer.ShownBuffer),
      "SetFramebuffer", error);
}

bool Sm3dlSm3dlPicaClientBridge::SetLcdForceBlack(bool forceBlack,
                                                     std::string *error) {
  return Complete(mClient.SetLcdForceBlack(forceBlack), "SetLcdForceBlack",
                  error);
}

bool Sm3dlSm3dlPicaClientBridge::TakePendingInterrupts(
    std::vector<uint8_t> *interrupts, std::string *error) {
  return Complete(mClient.TakeInterrupts(interrupts), "TakePendingInterrupts",
                  error);
}

uint64_t Sm3dlSm3dlPicaClientBridge::SubmissionSequence() const noexcept {
  return mSubmissionSequence;
}

void Sm3dlSm3dlPicaClientBridge::RestoreSubmissionSequence(
    uint64_t sequence) noexcept {
  mSubmissionSequence = sequence;
}

} // namespace Sm3dlNativeGame
